/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 二期升级引擎：JSON manifest 强类型解析（P2 §3.2 / AC-03 / AC-04）。
 * 本模块只做「字节流 -> 强类型 Manifest」的严格解析，不做网络、不解释业务版本新旧。
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

/**
 * @brief 已校验的升级清单。
 * 字段与 AC-03 Given 一致：version / packageUrl / sha256 / size（必填）
 * + releaseNotes / minSupportedVersion（可选）。
 */
struct Manifest
{
  QString version;       // 四段版本，第四段 8 位日期戳，如 1.27.75.20261215
  QUrl packageUrl;       // 仅 https + 非空 host + 无 query/fragment/userinfo
  QByteArray sha256;     // 64 位十六进制 ASCII（大小写不敏感比较在 Verifier 完成）
  qint64 size = 0;       // 正整数，程序包字节数
  QString releaseNotes;  // 可选
  // 可选字段：只接受合法四段版本号；缺失/非字符串/格式非法一律留空，
  // 留空表示不强制升级（fail-open，脏数据不得使整份 manifest 作废）。
  QString minSupportedVersion;

  /**
   * @brief 严格解析一段 manifest 响应字节。
   * @param raw       原始响应字节（可能带 BOM / 超长 / 非法 JSON）
   * @param out       解析成功时写入结果
   * @param rejectReason 失败时写入可区分的拒绝原因字符串（供 AC-04-2 日志逐字输出）
   * @return true 表示四个必填字段全部合法；false 表示任何一条防线命中。
   *
   * 拒绝原因字符串集合（与 AC-04-2 逐字一致，不得改动）：
   *   "manifest: missing field sha256"
   *   "manifest: field type mismatch"
   *   "manifest: response oversized"
   *   "manifest: BOM-prefixed response"
   *   "manifest: refused packageUrl"
   * 其余结构/取值错误使用 "manifest: <具体原因>"，保证可区分且不含隐私字段。
   */
  static bool parse(const QByteArray &raw, Manifest *out, QString *rejectReason);
};
