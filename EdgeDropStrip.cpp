/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "transfer/EdgeDropStrip.h"

#include "transfer/NativeDropTarget.h"

#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFont>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QUrl>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <ole2.h>
#include <oleauto.h>

namespace deskflow::gui {

namespace {
// V2.7：这条“投放带”不再有任何可见外观，只是一条 2 像素宽的透明接收面。
// 平时隐藏，只有鼠标左键按住（正在拖东西）时才贴到最近的屏幕边，纯粹用来接 OLE 拖放数据。
// 8 像素宽：肉眼看不见（alpha=1），但光标更容易落进来被 OLE 命中
constexpr int kThickness = 8;

// 自建一个几乎全透明的顶层窗口，专门接 OLE 拖放。
// Qt 的 Tool + WA_TranslucentBackground 窗口在部分机器上会拿到 RegisterDragDrop
// 判为无效的句柄（DRAGDROP_E_INVALIDHWND 0x80040101），绕开它最稳。
HWND createOverlayWindow()
{
  static const wchar_t *kClass = L"SevenValleysEdgeDropWnd";
  static bool registered = false;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  if (!registered) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = inst;
    wc.lpszClassName = kClass;
    if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
      registered = true;
    else
      return nullptr;
  }
  HWND h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED, kClass,
                           L"", WS_POPUP, 0, 0, kThickness, 300, nullptr, nullptr, inst, nullptr);
  if (h == nullptr)
    return nullptr;
  // alpha 给 1，肉眼看不见，但仍然是有效可命中的窗口
  SetLayeredWindowAttributes(h, 0, 1, LWA_ALPHA);
  return h;
}
} // namespace

EdgeDropStrip::EdgeDropStrip(QWidget *parent) : QWidget(parent)
{
  // 不抢焦点（否则会把资源管理器的拖拽打断），但仍然注册原生 OLE 拖放目标
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
  setAttribute(Qt::WA_ShowWithoutActivating, true);
  setAttribute(Qt::WA_NoSystemBackground, true);
  setAttribute(Qt::WA_TranslucentBackground, true);
  setCursor(Qt::ArrowCursor);
  setFocusPolicy(Qt::NoFocus);
  resize(kThickness, 300);

  m_hoverTimer = new QTimer(this);
  m_hoverTimer->setInterval(90);
  connect(m_hoverTimer, &QTimer::timeout, this, [this] {
    if (m_paths.isEmpty() || m_sent || !isVisible())
      return;
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
      return;
    // 光标顶到屏幕边那一像素就发，不做任何等待
    if (distanceToEdge(QCursor::pos()) <= 8)
      triggerSend(true);
  });
}

EdgeDropStrip::~EdgeDropStrip()
{
  if (m_nativeHandle != nullptr)
    removeNativeDropTarget(m_nativeHandle);
  if (m_overlay != nullptr) {
    if (m_nativeHandle != m_overlay)
      removeNativeDropTarget(m_overlay);
    DestroyWindow(static_cast<HWND>(m_overlay));
    m_overlay = nullptr;
  }
}

void EdgeDropStrip::ensureDropTarget()
{
  if (m_targetReady)
    return;
  // 失败后 1 秒内不重复尝试：边缘定时器 25ms 一跳，否则日志会被刷爆
  if (m_lastTry.isValid() && m_lastTry.elapsed() < 1000)
    return;
  m_lastTry.restart();
  // RegisterDragDrop 要求当前线程做过 OLE 初始化；Qt 不一定做过，这里自己补一次
  const HRESULT oleHr = OleInitialize(nullptr);
  Q_EMIT logLine(QStringLiteral("edge-target: ole=0x%1").arg(qulonglong(uint(oleHr)), 8, 16, QLatin1Char('0')));

  auto enterCb = [this](const QStringList &paths, const QPoint &pos) { handleEnter(paths, pos); };
  auto dropCb = [this](const QStringList &paths, const QPoint &pos) { handleDrop(paths, pos); };
  auto leaveCb = [this] { handleLeave(); };

  // 第一路：直接挂 Qt 窗口的 winId
  m_nativeHandle = reinterpret_cast<void *>(winId());
  long hr = installNativeDropTarget(m_nativeHandle, enterCb, dropCb, leaveCb);
  Q_EMIT logLine(QStringLiteral("edge-target: hwnd=%1 isWindow=%2 hr=0x%3")
                     .arg(qulonglong(reinterpret_cast<quintptr>(m_nativeHandle)))
                     .arg(IsWindow(static_cast<HWND>(m_nativeHandle)) ? 1 : 0)
                     .arg(qulonglong(uint(hr)), 8, 16, QLatin1Char('0')));

  if (hr < 0) {
    // 第二路：自建原生窗口，避开 Qt 窗口句柄的坑
    if (m_overlay == nullptr)
      m_overlay = createOverlayWindow();
    if (m_overlay != nullptr) {
      hr = installNativeDropTarget(m_overlay, enterCb, dropCb, leaveCb);
      Q_EMIT logLine(QStringLiteral("edge-target: overlay hwnd=%1 isWindow=%2 hr=0x%3")
                         .arg(qulonglong(reinterpret_cast<quintptr>(m_overlay)))
                         .arg(IsWindow(static_cast<HWND>(m_overlay)) ? 1 : 0)
                         .arg(qulonglong(uint(hr)), 8, 16, QLatin1Char('0')));
      if (hr >= 0)
        m_nativeHandle = m_overlay;
    } else {
      Q_EMIT logLine(QStringLiteral("edge-target: overlay 创建失败"));
    }
  }

  m_targetReady = hr >= 0;
  if (!m_targetReady) {
    // 原生注册失败时退回 Qt 自带的拖放目标，至少还有一条路
    setAcceptDrops(true);
    Q_EMIT logLine(QStringLiteral("edge-target: 原生注册失败，退回 Qt 拖放"));
  }
}

void EdgeDropStrip::dragEnterEvent(QDragEnterEvent *event)
{
  if (!event->mimeData()->hasUrls())
    return;
  QStringList paths;
  for (const auto &url : event->mimeData()->urls()) {
    if (url.isLocalFile())
      paths << url.toLocalFile();
  }
  Q_EMIT logLine(QStringLiteral("edge-qt-enter: %1 项").arg(paths.size()));
  event->acceptProposedAction();
  handleEnter(paths, QCursor::pos());
}

void EdgeDropStrip::dropEvent(QDropEvent *event)
{
  QStringList paths;
  for (const auto &url : event->mimeData()->urls()) {
    if (url.isLocalFile())
      paths << url.toLocalFile();
  }
  Q_EMIT logLine(QStringLiteral("edge-qt-drop: %1 项").arg(paths.size()));
  event->acceptProposedAction();
  handleDrop(paths, QCursor::pos());
}

int EdgeDropStrip::distanceToEdge(const QPoint &globalPos) const
{
  QScreen *screen = QGuiApplication::screenAt(globalPos);
  if (!screen)
    screen = QGuiApplication::primaryScreen();
  if (!screen)
    return 9999;
  const QRect area = screen->geometry();
  switch (m_edge) {
  case Edge::Right:
    return area.right() - globalPos.x();
  case Edge::Left:
    return globalPos.x() - area.left();
  case Edge::Top:
    return globalPos.y() - area.top();
  default:
    return area.bottom() - globalPos.y();
  }
}

void EdgeDropStrip::showNearCursor(const QPoint &globalPos)
{
  QScreen *screen = QGuiApplication::screenAt(globalPos);
  if (!screen)
    screen = QGuiApplication::primaryScreen();
  if (!screen)
    return;

  const QRect area = screen->geometry();
  const int distRight = area.right() - globalPos.x();
  const int distLeft = globalPos.x() - area.left();
  const int distTop = globalPos.y() - area.top();
  const int distBottom = area.bottom() - globalPos.y();
  const int best = qMin(qMin(distRight, distLeft), qMin(distTop, distBottom));

  QRect geo;
  if (best == distRight) {
    m_edge = Edge::Right;
    geo = QRect(area.right() - kThickness + 1, area.top(), kThickness, area.height());
  } else if (best == distLeft) {
    m_edge = Edge::Left;
    geo = QRect(area.left(), area.top(), kThickness, area.height());
  } else if (best == distTop) {
    m_edge = Edge::Top;
    geo = QRect(area.left(), area.top(), area.width(), kThickness);
  } else {
    m_edge = Edge::Bottom;
    geo = QRect(area.left(), area.bottom() - kThickness + 1, area.width(), kThickness);
  }

  if (geometry() != geo)
    setGeometry(geo);
  if (!isVisible()) {
    show();
    raise();
    Q_EMIT dragHovered();
  }
  ensureDropTarget();
  // 兜底窗口跟着贴到同一条边上，并且永远置顶
  if (m_overlay != nullptr) {
    SetWindowPos(static_cast<HWND>(m_overlay), HWND_TOPMOST, geo.x(), geo.y(), geo.width(), geo.height(),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
}

void EdgeDropStrip::handleEnter(const QStringList &paths, const QPoint &pos)
{
  m_lastPos = pos;
  m_hot = true;
  // 注意：这里绝对不能碰 SetCursorPos。OLE 拖拽进行中挪光标会把投放判定打断，
  // 边缘条会认为光标已离开边缘，整个跨屏投放就失效了（V3.43 踩过这个坑）。
  if (paths != m_paths) {
    m_paths = paths;
    m_sent = false;
    m_hoverSince.restart();
    Q_EMIT logLine(QStringLiteral("edge-enter: %1 项").arg(paths.size()));
  }
  if (!m_hoverTimer->isActive())
    m_hoverTimer->start();
  update();
}

void EdgeDropStrip::handleDrop(const QStringList &paths, const QPoint &pos)
{
  m_lastPos = pos;
  m_hot = false;
  if (!paths.isEmpty() && paths != m_paths) {
    m_paths = paths;
    m_sent = false;
  }
  triggerSend(false);
  dismiss();
}

void EdgeDropStrip::handleLeave()
{
  m_hot = false;
  m_hoverSince.restart();
  update();
}

void EdgeDropStrip::triggerSend(bool autoSend)
{
  if (m_paths.isEmpty() || m_sent)
    return;
  m_sent = true;
  const QStringList paths = m_paths;
  Q_EMIT logLine(QStringLiteral("edge-send: %1 项 auto=%2").arg(paths.size()).arg(autoSend ? 1 : 0));
  Q_EMIT filesDropped(paths, autoSend);
}

void EdgeDropStrip::dismiss()
{
  if (isVisible())
    hide();
  if (m_overlay != nullptr)
    ShowWindow(static_cast<HWND>(m_overlay), SW_HIDE);
  m_hot = false;
  if (!m_sent)
    m_paths.clear();
}

void EdgeDropStrip::paintEvent(QPaintEvent *event)
{
  // V2.7：完全透明，不画任何东西。屏幕上不会出现这条带子。
  Q_UNUSED(event)
}

} // namespace deskflow::gui
