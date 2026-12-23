/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * pending.json / result.json 读写与字段白名单（P2 §3.2 / §2.2）。
 * 路径固定 applicationDirPath()/update-state.json；helper 与主程序共用同一解析，避免结构漂移。
 */

#pragma once

#include <QByteArray>
#include <QString>

struct PendingState
{
  // 字段白名单（仅这些键，不写入任何其它字段）。
  QString targetExe;   // 目标 exe 绝对路径（SevenValleys.exe）
  QString coreExe;     // 目标 core exe 绝对路径（SevenValleys-core.exe）
  QString sourceDir;   // 已解包的新 exe 所在临时目录
  QString version;     // 目标版本
  QByteArray sha256;   // 新 exe 期望 sha256（hex）
  QString mode;        // 固定 "replace"

  QString resultOk;    // result.json: "true" / "false"
  QString resultReason;
  QString resultVersion;

  static QString stateFilePath();

  /** 读取 pending 部分到本对象；文件不存在/字段缺失返回 false。 */
  bool read(QString *error = nullptr);
  /** 写入 pending 部分（保留已有 result 字段）；失败返回 false。 */
  static bool writePending(const PendingState &state, QString *error = nullptr);
  /** 写入 result 部分；失败返回 false。 */
  static bool writeResult(bool ok, const QString &version, const QString &reason, QString *error = nullptr);
  /** 读取 result 部分；无有效 result 返回 false。 */
  static bool readResult(QString *version, QString *reason, QString *error = nullptr);
  /** 清除 pending 字段（保留 result 供启动展示）。 */
  static void clearPending();
  /** 清除 result 字段（启动展示过一次后调用，避免重复提示）。 */
  static void clearResult();
};
