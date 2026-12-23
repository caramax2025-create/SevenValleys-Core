/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "UpdateProgressDialog.h"

#include <QCloseEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
const auto kBgDeep = QStringLiteral("#0B1220");
const auto kFgBright = QStringLiteral("#E7F3FA");
const auto kFgSoft = QStringLiteral("#8FA6C4");
const auto kAccent = QStringLiteral("#4FC3F7");
const auto kBtnBase = QStringLiteral(
    "QPushButton { background: #16283F; color: #C9DCF0; border: 1px solid #274257; "
    "border-radius: 6px; padding: 6px 18px; }"
    "QPushButton:hover { background: #1D3A5C; color: #E4FFFF; }");
} // namespace

UpdateProgressDialog::UpdateProgressDialog(QWidget *parent)
    : QDialog(parent)
{
  setWindowTitle(QStringLiteral("正在升级"));
  setModal(true);
  setMinimumWidth(420);
  setStyleSheet(QStringLiteral("QDialog { background: %1; color: %2; }").arg(kBgDeep, kFgBright));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(24, 22, 24, 20);
  layout->setSpacing(10);

  m_label = new QLabel(QStringLiteral("正在准备升级…"), this);
  QFont f = m_label->font();
  f.setPointSize(11);
  m_label->setFont(f);
  m_label->setStyleSheet(QStringLiteral("color: %1;").arg(kFgBright));
  m_label->setWordWrap(true);
  layout->addWidget(m_label);

  m_bar = new QProgressBar(this);
  m_bar->setRange(0, 100);
  m_bar->setValue(0);
  m_bar->setTextVisible(true);
  m_bar->setStyleSheet(QStringLiteral(
      "QProgressBar { background: #0E1C30; border: 1px solid #274257; border-radius: 6px; "
      "color: #C9DCF0; text-align: center; }"
      "QProgressBar::chunk { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #3AA6D8,stop:1 #4FC3F7); }"));
  layout->addWidget(m_bar);

  auto *buttons = new QHBoxLayout();
  buttons->addStretch(1);
  m_btnRetry = new QPushButton(QStringLiteral("重试"), this);
  m_btnCancel = new QPushButton(QStringLiteral("取消"), this);
  m_btnRetry->setStyleSheet(kBtnBase);
  m_btnCancel->setStyleSheet(kBtnBase);
  m_btnRetry->setVisible(false);
  buttons->addWidget(m_btnRetry);
  buttons->addWidget(m_btnCancel);

  // 失败态出口：小号、暗色次要样式；默认隐藏，只在 showFailure() 显示。
  // 「取消」= 放弃升级回到主界面；「退出程序」= 真正退出软件，二者语义严格区分。
  m_btnQuit = new QPushButton(QStringLiteral("退出程序"), this);
  m_btnQuit->setStyleSheet(kBtnBase);
  QFont quitFont = m_btnQuit->font();
  quitFont.setPointSize(quitFont.pointSize() - 1);
  m_btnQuit->setFont(quitFont);
  m_btnQuit->setVisible(false);
  buttons->addWidget(m_btnQuit);
  layout->addSpacing(8);
  layout->addLayout(buttons);

  connect(m_btnCancel, &QPushButton::clicked, this, [this]() {
    Q_EMIT cancelled();
    reject();
  });
  connect(m_btnRetry, &QPushButton::clicked, this, [this]() {
    Q_EMIT retry();
  });
  connect(m_btnQuit, &QPushButton::clicked, this, [this]() {
    // 不复用 cancelled()：那边只取消升级并 hide 进度框，不会退出程序。
    Q_EMIT quitRequested();
  });
}

void UpdateProgressDialog::setStage(const QString &text, int percent)
{
  m_label->setText(text);
  m_label->setStyleSheet(QStringLiteral("color: %1;").arg(kFgBright));
  m_bar->setValue(qBound(0, percent, 100));
  // 重试后回到进行中：退出出口只在失败态出现。
  if (m_btnQuit)
    m_btnQuit->setVisible(false);
}

void UpdateProgressDialog::showFailure(const QString &message, bool retryable)
{
  m_label->setText(message);
  m_label->setStyleSheet(QStringLiteral("color: #FF8A95;"));
  m_bar->setValue(0);
  m_btnRetry->setVisible(retryable);
  m_btnCancel->setText(QStringLiteral("取消"));
  m_btnQuit->setVisible(true); // 失败不锁死：任何失败态都给用户明确的退出程序出口
}

void UpdateProgressDialog::closeEvent(QCloseEvent *event)
{
  Q_EMIT cancelled();
  QDialog::closeEvent(event);
}
