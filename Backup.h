/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 二期升级引擎：备份与逐字节回滚（P2 §3.2 / §4.7 / AC-07 / AC-09）。
 */

#pragma once

#include <QString>

class Backup
{
public:
  /**
   * @brief 备份 exe 到同目录 <exe>.bak，并校验 .bak SHA256 == 原文件。
   * 固定保留 1 份（下次升级前覆盖）。成功日志 "backup created"（AC-07-2）。
   */
  static bool backup(const QString &exePath);

  /**
   * @brief 用 <exe>.bak 逐字节覆盖回 <exePath>，并校验 SHA256 一致。
   * 成功日志 "rollback: restored from backup"（AC-09-2/3）。
   */
  static bool rollback(const QString &exePath);

  /** @brief 备份文件路径：<exePath>.bak */
  static QString backupPath(const QString &exePath);
};
