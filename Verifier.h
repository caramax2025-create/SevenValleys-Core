/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 二期升级引擎：SHA256 校验（P2 §3.2 / AC-07 / AC-08）。
 */

#pragma once

#include <QByteArray>
#include <QString>

class Verifier
{
public:
  /** 分块（1MB）计算文件 SHA256，返回 64 位小写十六进制；读失败返回空 QByteArray。 */
  static QByteArray sha256OfFile(const QString &path);

  /**
   * @brief 校验文件 SHA256 与期望值是否相等（大小写不敏感）。
   * @param path          本地文件（临时缓存包 / .bak）
   * @param expectedHex   manifest 中的 64 位十六进制
   * @param computedHexOut 输出计算得到的 64 位小写十六进制（供日志/证据）
   * @return true=一致（日志 sha256 verify: pass），false=不一致（日志 sha256 verify: fail）
   *
   * 日志精确输出 "sha256 verify: pass" / "sha256 verify: fail" 加两个 64 位串（AC-07-1 / AC-08-1）。
   */
  static bool verify(const QString &path, const QByteArray &expectedHex, QByteArray *computedHexOut = nullptr);
};
