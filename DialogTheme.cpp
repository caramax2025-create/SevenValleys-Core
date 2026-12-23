/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DialogTheme.h"

#include <QColor>
#include <QDialog>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#endif

#ifdef Q_OS_WIN
namespace {

void paintCaptionDark(QWidget *widget)
{
  if (widget == nullptr)
    return;
  auto hwnd = reinterpret_cast<HWND>(widget->winId());
  if (hwnd == nullptr || !::IsWindow(hwnd))
    return;
  const DWORD dark = 1;
  // 先套暗色资源管理器主题让三个按钮画成浅色，再写 DWM 深色属性；反过来标题栏会被刷回白
  ::SetWindowTheme(hwnd, L"DarkMode_Explorer", L"DarkMode_Explorer");
  ::DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(20), &dark, sizeof(dark));
  ::DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(19), &dark, sizeof(dark));
  ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
}

// 只在构造时设一次不够：Qt 每次 show 都会重建非客户区，标题栏又变白。
// 挂个事件过滤器，每次显示/句柄变化都补一次。
class CaptionWatcher : public QObject
{
public:
  explicit CaptionWatcher(QWidget *target) : QObject(target), m_target(target) {}

protected:
  bool eventFilter(QObject *watched, QEvent *event) override
  {
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::WinIdChange:
    case QEvent::Polish:
      QTimer::singleShot(30, m_target, [this] { paintCaptionDark(m_target); });
      break;
    default:
      break;
    }
    return QObject::eventFilter(watched, event);
  }

private:
  QWidget *m_target = nullptr;
};

// Win10 上 DWM 的深色标题栏对 Qt 对话框时灵时不灵（每次 show 都会被系统刷回浅色），
// 干脆不用原生标题栏：去掉系统边框，自己画一条深色标题条，按钮也自己画。
// 关闭符之前用字符 \u2715 / \u00D7 渲染，某些字体下会缩成一个小点甚至缺字，
// 这里直接画两条线，跟字体彻底脱钩。
static QPixmap closeGlyphPixmap(const QColor &color)
{
  QPixmap pm(32, 32);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  QPen pen(color, 3.2);
  pen.setCapStyle(Qt::RoundCap);
  p.setPen(pen);
  p.drawLine(QPointF(9.0, 9.0), QPointF(23.0, 23.0));
  p.drawLine(QPointF(23.0, 9.0), QPointF(9.0, 23.0));
  p.end();
  pm.setDevicePixelRatio(2.0);
  return pm;
}

static QIcon closeGlyphIcon()
{
  QIcon icon;
  icon.addPixmap(closeGlyphPixmap(QColor(0xC9, 0xDC, 0xF0)), QIcon::Normal);
  icon.addPixmap(closeGlyphPixmap(QColor(0xFF, 0xFF, 0xFF)), QIcon::Active);
  icon.addPixmap(closeGlyphPixmap(QColor(0xFF, 0xFF, 0xFF)), QIcon::Selected);
  return icon;
}

class DarkCaptionBar : public QWidget
{
public:
  DarkCaptionBar(QDialog *target, const QString &title) : QWidget(target), m_target(target)
  {
    setObjectName(QStringLiteral("svCaptionBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(34);
    setStyleSheet(QStringLiteral(
        "QWidget#svCaptionBar{background:#0C1B2D;border-top-left-radius:10px;border-top-right-radius:10px;}"
        "QLabel#svCaptionText{color:#9FD3E8;font-size:12px;background:transparent;}"
        "QPushButton#svCaptionClose{background:transparent;border:none;border-radius:5px;padding:0;}"
        "QPushButton#svCaptionClose:hover{background:#C0392B;}"
    ));
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(14, 0, 6, 0);
    h->setSpacing(8);
    auto *lab = new QLabel(title, this);
    lab->setObjectName(QStringLiteral("svCaptionText"));
    h->addWidget(lab);
    h->addStretch(1);
    auto *close = new QPushButton(this);
    close->setObjectName(QStringLiteral("svCaptionClose"));
    close->setFixedSize(30, 24);
    close->setIcon(closeGlyphIcon());
    close->setIconSize(QSize(16, 16));
    close->setFlat(true);
    close->setCursor(Qt::PointingHandCursor);
    close->setToolTip(QObject::tr("关闭"));
    connect(close, &QPushButton::clicked, target, &QWidget::close);
    h->addWidget(close);
  }

protected:
  void mousePressEvent(QMouseEvent *event) override
  {
    if (event->button() == Qt::LeftButton)
      m_dragOffset = event->globalPosition().toPoint() - m_target->frameGeometry().topLeft();
  }

  void mouseMoveEvent(QMouseEvent *event) override
  {
    if ((event->buttons() & Qt::LeftButton) && !m_dragOffset.isNull())
      m_target->move(event->globalPosition().toPoint() - m_dragOffset);
  }

  void mouseReleaseEvent(QMouseEvent *) override { m_dragOffset = QPoint(); }

private:
  QDialog *m_target = nullptr;
  QPoint m_dragOffset;
};

// 把对话框换成无边框 + 自绘标题条；已经有标题条的对话框不重复加
void installDarkCaption(QDialog *dlg)
{
  if (dlg == nullptr || dlg->property("svDarkCaption").toBool())
    return;
  auto *layout = qobject_cast<QVBoxLayout *>(dlg->layout());
  if (layout == nullptr)
    return;
  dlg->setProperty("svDarkCaption", true);
  dlg->setWindowFlag(Qt::FramelessWindowHint, true);
  const QString title = dlg->windowTitle();
  auto *bar = new DarkCaptionBar(dlg, title);
  layout->insertWidget(0, bar);
  // 多出来一条标题条，窗口高度跟着加，别把内容挤扁
  const int baseHeight = qMax(dlg->height(), dlg->sizeHint().height());
  dlg->resize(dlg->width(), baseHeight + bar->height());
}

} // namespace
#endif

void DialogTheme::apply(QWidget *widget)
{
  if (widget == nullptr)
    return;

  QPalette pal = widget->palette();
  pal.setColor(QPalette::Window, QColor(0x0B, 0x1A, 0x2E));
  pal.setColor(QPalette::WindowText, QColor(0xDC, 0xEB, 0xF7));
  pal.setColor(QPalette::Base, QColor(0x0C, 0x1B, 0x2D));
  pal.setColor(QPalette::AlternateBase, QColor(0x12, 0x2A, 0x46));
  pal.setColor(QPalette::Text, QColor(0xE7, 0xF3, 0xFA));
  pal.setColor(QPalette::Button, QColor(0x16, 0x32, 0x4E));
  pal.setColor(QPalette::ButtonText, QColor(0xDC, 0xEB, 0xF7));
  pal.setColor(QPalette::Highlight, QColor(0x2F, 0xB8, 0xD4));
  pal.setColor(QPalette::HighlightedText, QColor(0x04, 0x20, 0x2E));
  pal.setColor(QPalette::ToolTipBase, QColor(0x12, 0x2A, 0x46));
  pal.setColor(QPalette::ToolTipText, QColor(0xDC, 0xEB, 0xF7));
  pal.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6B, 0x86, 0x9C));
  pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6B, 0x86, 0x9C));
  pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x5E, 0x77, 0x8C));
  widget->setPalette(pal);

  // 上游给服务器配置对话框只开了标题和系统菜单两个标志，右上角的关闭按钮实际是禁用的，
  // 点上去毫无反应。这里补回关闭按钮。
  widget->setWindowFlag(Qt::WindowCloseButtonHint, true);

  widget->setStyleSheet(QStringLiteral(R"QSS(QDialog { background: #0B1A2E; }
QLabel { color: #DCEBF7; background: transparent; }
QLabel:disabled { color: #6B869C; }
QGroupBox {
  color: #9FD3E8; border: 1px solid #1D3A5C; border-radius: 10px;
  margin-top: 14px; padding-top: 8px; font-weight: 600;
}
QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; color: #9FD3E8; }
QGroupBox:disabled { color: #6B869C; border-color: #17293C; }
QTabWidget::pane { border: 1px solid #1D3A5C; border-radius: 8px; background: #0F2036; top: -1px; }
QTabBar::tab {
  background: #101F33; color: #9FB6C8; padding: 6px 16px;
  border: 1px solid #1D3A5C; border-bottom: none;
  border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 2px;
}
QTabBar::tab:selected { background: #122A46; color: #E4FFFF; }
QTabBar::tab:hover:!selected { color: #E4FFFF; }
QPushButton {
  background: #16324E; color: #DCEBF7; border: 1px solid #245070;
  border-radius: 8px; padding: 5px 14px;
}
QPushButton:hover { background: #1C3E60; }
QPushButton:pressed { background: #12283F; }
QPushButton:default { border-color: #2FB8D4; }
QPushButton:disabled { background: #142434; color: #5E778C; border-color: #1E3450; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
  background: #0C1B2D; color: #E7F3FA; border: 1px solid #22405F;
  border-radius: 6px; padding: 3px 7px;
  selection-background-color: #2FB8D4; selection-color: #04202E;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: #2FB8D4; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled {
  color: #6B869C; background: #101E2E; border-color: #1A2C3F;
}
QComboBox::drop-down { border: none; width: 18px; }
QComboBox::down-arrow { image: none; border-left: 4px solid transparent; border-right: 4px solid transparent; border-top: 5px solid #9FD3E8; width: 0; height: 0; margin-right: 6px; }
QComboBox QAbstractItemView {
  background: #0F2036; color: #E7F3FA; border: 1px solid #22405F;
  selection-background-color: #1B4A66; selection-color: #E4FFFF; outline: none;
}
QCheckBox, QRadioButton { color: #DCEBF7; background: transparent; spacing: 6px; }
QCheckBox:disabled, QRadioButton:disabled { color: #6B869C; }
QListView, QTreeView, QTableView, QListWidget, QTreeWidget, QTableWidget {
  background: #0C1B2D; color: #E7F3FA; border: 1px solid #1D3A5C;
  border-radius: 8px; outline: none;
  selection-background-color: #1B4A66; selection-color: #E4FFFF;
}
QListView::item, QTreeView::item { padding: 2px 4px; }
QTableView::item { color: #E7F3FA; }
QTableView { gridline-color: #1B3450; }
QTextEdit, QPlainTextEdit, QTextBrowser {
  background: #0C1B2D; color: #E7F3FA; border: 1px solid #1D3A5C; border-radius: 8px;
}
QScrollArea { background: transparent; border: none; }
QHeaderView::section { background: #122A46; color: #9FD3E8; border: none; padding: 4px 6px; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
QScrollBar::handle:vertical { background: #2A4A6E; border-radius: 4px; min-height: 24px; }
QScrollBar::handle:vertical:hover { background: #35618A; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
QScrollBar::handle:horizontal { background: #2A4A6E; border-radius: 4px; min-width: 24px; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QToolTip { background: #122A46; color: #DCEBF7; border: 1px solid #245070; padding: 4px 6px; }
QSplitter::handle { background: #1D3A5C; }
)QSS"));

#ifdef Q_OS_WIN
  // 对话框统一走自绘深色标题条，不再赌系统能不能把原生标题栏画深
  if (auto *dlg = qobject_cast<QDialog *>(widget)) {
    installDarkCaption(dlg);
    return;
  }
  // 非对话框窗口仍然走 DWM 深色属性
  widget->installEventFilter(new CaptionWatcher(widget));
  QTimer::singleShot(0, widget, [widget] { paintCaptionDark(widget); });
  QTimer::singleShot(150, widget, [widget] { paintCaptionDark(widget); });
#endif
}
