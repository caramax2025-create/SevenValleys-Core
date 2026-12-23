/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 - 2026 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "LogDock.h"
#include "LogWidget.h"
#include "SearchWidget.h"

#include <QColor>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
// 日志标题栏是深色底，但系统浅色模式下 QIcon::fromTheme 取到的是深色图标，
// 深图标压在深底上就“看不清”。这里把图标统一染成浅色，与仪表盘风格一致。
QPixmap svTinted(const QPixmap &src, const QColor &color)
{
  if (src.isNull())
    return src;
  QPixmap out(src.size());
  out.fill(Qt::transparent);
  QPainter p(&out);
  p.drawPixmap(0, 0, src);
  p.setCompositionMode(QPainter::CompositionMode_SourceIn);
  p.fillRect(out.rect(), color);
  p.end();
  return out;
}

QIcon svLightIcon(const QString &themeName, const QSize &size)
{
  const QIcon src = QIcon::fromTheme(themeName);
  const QPixmap pm = src.pixmap(size * 2);
  if (pm.isNull())
    return src;
  return QIcon(svTinted(pm, QColor(QStringLiteral("#DCEAF7"))));
}
} // namespace

LogDock::LogDock(QWidget *parent)
    : QDockWidget(tr("Log"), parent),
      m_textLog{new LogWidget(this)},
      m_btnClose{new QPushButton(this)},
      m_btnFloat{new QPushButton(this)},
      m_lblTitle{new QLabel(tr("Log"), this)},
      m_searchWidget{new SearchWidget(this)}
{
  connect(m_searchWidget, &SearchWidget::findNext, m_textLog, &LogWidget::findNext);
  connect(m_searchWidget, &SearchWidget::findPrevious, m_textLog, &LogWidget::findPrevious);

  const auto iconSize = QSize(fontMetrics().height() - 2, fontMetrics().height() - 2);
  const auto maxBtnSize = QSize(fontMetrics().height() + 2, fontMetrics().height() + 2);

  m_btnFloat->setFixedSize(maxBtnSize);
  m_btnFloat->setCheckable(true);
  m_btnFloat->setFlat(true);
  m_btnFloat->setIcon(svLightIcon(QStringLiteral("window-minimize-pip"), iconSize));
  m_btnFloat->setIconSize(iconSize);
  m_btnFloat->setToolTip(tr("Detach from window"));
  connect(m_btnFloat, &QPushButton::toggled, this, &LogDock::setFloating);

  m_btnClose->setFixedSize(maxBtnSize);
  m_btnClose->setFlat(true);
  m_btnClose->setIcon(svLightIcon(QStringLiteral("view-close"), iconSize));
  m_btnClose->setIconSize(iconSize);
  m_btnClose->setToolTip(tr("Close Log"));
  connect(m_btnClose, &QPushButton::clicked, this, &QDockWidget::hide);

  // 搜索组件里的三个按钮（搜索/下一个/上一个）同样染成浅色图标
  for (auto *btn : m_searchWidget->findChildren<QPushButton *>()) {
    const QIcon ic = btn->icon();
    if (!ic.isNull())
      btn->setIcon(QIcon(svTinted(ic.pixmap(QSize(32, 32)), QColor(QStringLiteral("#DCEAF7")))));
  }

  auto titleWidget = new QWidget(this);
  titleWidget->installEventFilter(this);
  titleWidget->setAttribute(Qt::WA_StyledBackground, true);

  // 深色日志面板的标题栏：整条压成深色（原来是系统白底，和仪表盘割裂），
  // 按钮加底色、边框和 hover 高亮，图标已在上面染成浅色，搜索框也改成深色。
  titleWidget->setObjectName(QStringLiteral("svLogTitleBar"));
  titleWidget->setStyleSheet(QStringLiteral(
      "#svLogTitleBar{background:#0C1B2D;}"
      "#svLogTitleBar QLabel{color:#9FD3E8;}"
      "#svLogTitleBar QPushButton{"
      "background:#1B3552;"
      "color:#DCEAF7;"
      "border:1px solid #3A5C84;"
      "border-radius:5px;"
      "}"
      "#svLogTitleBar QPushButton:hover{background:#26466A;border-color:#5A8FBF;}"
      "#svLogTitleBar QPushButton:checked{background:#26466A;border-color:#6EB1E8;}"
      "#svLogTitleBar QPushButton:pressed{background:#10233A;}"
      "#svLogTitleBar QLineEdit{background:#0B1826;color:#DCEAF7;border:1px solid #3A5C84;"
      "border-radius:4px;padding:1px 6px;}"));

  auto titleLayout = new QHBoxLayout(titleWidget);
  titleLayout->addWidget(m_lblTitle, Qt::AlignLeft | Qt::AlignVCenter);
  titleLayout->addSpacerItem(new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Fixed));
  titleLayout->addWidget(m_searchWidget, Qt::AlignRight | Qt::AlignVCenter);
  titleLayout->addWidget(m_btnFloat, Qt::AlignRight | Qt::AlignVCenter);
  titleLayout->addWidget(m_btnClose, Qt::AlignRight | Qt::AlignVCenter);
  setTitleBarWidget(titleWidget);

  auto bodyWidget = new QWidget(this);
  auto bodyLayout = new QVBoxLayout(bodyWidget);
  bodyLayout->addWidget(m_textLog);
  setWidget(bodyWidget);

  setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetFloatable);
  setAllowedAreas(Qt::BottomDockWidgetArea);
}

void LogDock::appendLine(const QString &msg)
{
  m_textLog->appendLine(msg);
}

void LogDock::setFloating(bool floating)
{
  if (floating) {
    m_btnFloat->setToolTip(tr("Attach to window"));
    m_btnFloat->setIcon(svLightIcon(QStringLiteral("window-restore-pip"), m_btnFloat->iconSize()));
    setWindowFlags(Qt::Dialog);
  } else {
    m_btnFloat->setToolTip(tr("Detach from window"));
    m_btnFloat->setIcon(svLightIcon(QStringLiteral("window-minimize-pip"), m_btnFloat->iconSize()));
    setWindowFlags(Qt::Widget);
  }
  m_lblTitle->setVisible(!floating);
  m_btnClose->setVisible(!floating);
  show();
}

bool LogDock::eventFilter(QObject *watched, QEvent *event)
{
  // Filter out doubleclick on the titlebar, we only want the dock to float if the user users the button on the dock
  if (watched == titleBarWidget() && event->type() == QEvent::MouseButtonDblClick)
    return true;
  return false;
}

void LogDock::changeEvent(QEvent *e)
{
  QDockWidget::changeEvent(e);
  if (e->type() != QEvent::LanguageChange)
    return;

  setWindowTitle(tr("Log"));
  m_lblTitle->setText(tr("Log"));
  m_btnFloat->setToolTip(tr("Detach from window"));
  m_btnClose->setToolTip(tr("Close Log"));
  if (isFloating())
    m_btnFloat->setToolTip(tr("Attach to window"));
  else
    m_btnFloat->setToolTip(tr("Detach from window"));
}
