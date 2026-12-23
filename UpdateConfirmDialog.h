/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 升级确认框：列出当前版本 / 目标版本 / 包大小 / 校验方式（P2 §3.2 / AC-06）。
 * 纯中文硬编码、暗色星空风格；只收集用户意愿，不触发任何网络/写盘。
 * 四点加固：增加「暂不升级」按钮，携带目标版本供 QSettings 持久化（AC-01/02）。
 * 强制模式（mandatory=true，由 manifest.minSupportedVersion 判定）：只留「立即升级」+「退出程序」，
 * 禁用 X/Esc，不允许「暂不升级/取消」跳过升级；「退出程序」是用户拍板的失败不锁死出口。
 */

#pragma once

#include "gui/updater/Manifest.h"

#include <QDialog>

class UpdateConfirmDialog : public QDialog
{
  Q_OBJECT
public:
  // mandatory 放在 parent 之后并默认 false：既有两参数调用行为完全不变（AC-01/02）。
  explicit UpdateConfirmDialog(const Manifest &manifest, QWidget *parent = nullptr, bool mandatory = false);

Q_SIGNALS:
  void confirmed();
  void cancelled();
  /** 用户选择跳过该版本；参数为 manifest.version，供 MainWindow 写 QSettings。 */
  void skipped(const QString &version);
  /** 仅强制模式：用户点「退出程序」，MainWindow 接既有退出流程（m_actionQuit->trigger()）。 */
  void quitRequested();

private:
  void reject() override; // 关闭（X/Esc）等同取消；强制模式下直接忽略

  QString m_version;       // 目标版本，点击「暂不升级」时随信号发出
  bool m_mandatory = false; // 强制模式：不可跳过、不可 X/Esc 关闭
};
