/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "UpdateConfirmDialog.h"

#include "common/VersionInfo.h"

#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtGlobal>

namespace {
// 与一期登录框一致的暗色星空配色。
const auto kBgDeep = QStringLiteral("#0B1220");
const auto kFgBright = QStringLiteral("#E7F3FA");
const auto kFgSoft = QStringLiteral("#8FA6C4");
const auto kAccent = QStringLiteral("#4FC3F7");

QString humanSize(qint64 bytes)
{
  if (bytes <= 0)
    return QStringLiteral("未知");
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  if (mb >= 1.0)
    return QStringLiteral("%1 MB").arg(mb, 0, 'f', 1);
  return QStringLiteral("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
}
} // namespace

UpdateConfirmDialog::UpdateConfirmDialog(const Manifest &manifest, QWidget *parent, bool mandatory)
    : QDialog(parent),
      m_version(manifest.version),
      m_mandatory(mandatory)
{
  setWindowTitle(m_mandatory ? QStringLiteral("此版本必须升级") : QStringLiteral("发现新版本"));
  setModal(true);
  setMinimumWidth(420);
  setStyleSheet(QStringLiteral("QDialog { background: %1; color: %2; }")
                    .arg(kBgDeep, kFgBright));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(24, 22, 24, 20);
  layout->setSpacing(10);

  auto *title = new QLabel(
      m_mandatory ? QStringLiteral("此版本必须升级，请立即升级后继续使用")
                  : QStringLiteral("发现新版本，是否立即升级？"),
      this);
  QFont tf = title->font();
  tf.setPointSize(13);
  tf.setBold(true);
  title->setFont(tf);
  title->setStyleSheet(QStringLiteral("color: %1;").arg(kAccent));
  layout->addWidget(title);

  auto addRow = [this, layout](const QString &label, const QString &value) {
    auto *row = new QHBoxLayout();
    auto *l = new QLabel(label, this);
    l->setStyleSheet(QStringLiteral("color: %1;").arg(kFgSoft));
    auto *v = new QLabel(value, this);
    v->setStyleSheet(QStringLiteral("color: %1;").arg(kFgBright));
    v->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row->addWidget(l);
    row->addStretch(1);
    row->addWidget(v);
    layout->addLayout(row);
  };

  addRow(QStringLiteral("当前版本："), QString::fromUtf8(kVersion));
  addRow(QStringLiteral("目标版本："), manifest.version);
  addRow(QStringLiteral("包大小："), humanSize(manifest.size));
  addRow(QStringLiteral("校验方式："), QStringLiteral("SHA256"));

  QString noteText = QStringLiteral("升级将在下载并校验通过后自动完成；若失败会自动回滚到原版本。");
  if (m_mandatory)
    noteText.prepend(QStringLiteral("升级后才能继续使用本软件。")); // 面向普通用户，不用技术黑话
  auto *note = new QLabel(noteText, this);
  note->setWordWrap(true);
  note->setStyleSheet(QStringLiteral("color: %1;").arg(kFgSoft));
  layout->addSpacing(6);
  layout->addWidget(note);

  auto *buttons = new QHBoxLayout();
  buttons->addStretch(1);
  const QString btnStyle = QStringLiteral(
      "QPushButton { background: #16283F; color: #C9DCF0; border: 1px solid #274257; "
      "border-radius: 6px; padding: 6px 18px; }"
      "QPushButton:hover { background: #1D3A5C; color: #E4FFFF; }");

  if (m_mandatory) {
    // 强制模式不创建「暂不升级/取消」按钮，因此永远不会发 skipped 信号。
    // 「退出程序」是用户拍板的出口：下载失败可退出，但不能跳过升级继续使用。
    auto *btnQuit = new QPushButton(QStringLiteral("退出程序"), this);
    btnQuit->setStyleSheet(btnStyle);
    QFont quitFont = btnQuit->font();
    quitFont.setPointSize(quitFont.pointSize() - 1);
    btnQuit->setFont(quitFont);
    buttons->addWidget(btnQuit);
    connect(btnQuit, &QPushButton::clicked, this, [this]() {
      // 绕过被禁用的 reject()：先自行 done 关闭，再发独立信号走 MainWindow 既有退出清理流程。
      QDialog::done(QDialog::Rejected);
      Q_EMIT quitRequested();
    });
  } else {
    auto *btnSkip = new QPushButton(QStringLiteral("暂不升级"), this);
    auto *btnCancel = new QPushButton(QStringLiteral("取消"), this);
    btnSkip->setStyleSheet(btnStyle);
    btnCancel->setStyleSheet(btnStyle);
    buttons->addWidget(btnSkip);
    buttons->addWidget(btnCancel);
    connect(btnCancel, &QPushButton::clicked, this, [this]() {
      reject();
    });
    connect(btnSkip, &QPushButton::clicked, this, [this]() {
      // 先带版本发信号（MainWindow 落盘 QSettings），再直接 done 关闭；
      // 不走 reject()，避免同时触发 cancelled() 让控制器误判为「取消确认」。
      Q_EMIT skipped(m_version);
      QDialog::done(QDialog::Rejected);
    });
  }

  // AC-01/02 要求确认弹窗含「立即升级」按钮；沿用既有 accept + confirmed 链路。
  auto *btnOk = new QPushButton(QStringLiteral("立即升级"), this);
  btnOk->setStyleSheet(QStringLiteral(
      "QPushButton { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #3AA6D8,stop:1 #4FC3F7); "
      "color: #071522; border: none; border-radius: 6px; padding: 6px 18px; font-weight: bold; }"
      "QPushButton:hover { background: #6FD4FA; }"));
  buttons->addWidget(btnOk);
  connect(btnOk, &QPushButton::clicked, this, [this]() {
    accept();
    Q_EMIT confirmed();
  });

  layout->addSpacing(10);
  layout->addLayout(buttons);
}

void UpdateConfirmDialog::reject()
{
  // 强制模式：X / Esc 一律无效，既不关闭也不发 cancelled()，杜绝绕过升级继续使用。
  if (m_mandatory) {
    qWarning().noquote() << QStringLiteral("mandatory update dialog: X/Esc close ignored");
    return;
  }
  Q_EMIT cancelled();
  QDialog::reject();
}
