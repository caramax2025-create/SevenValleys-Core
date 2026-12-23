/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Manifest.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QtGlobal>

namespace {

// 与架构 §2.4 / §4.1 一致：response ≤ 64KB（65536B）。BOM 一律拒绝。
constexpr qsizetype kMaxManifestResponseBytes = 65536;

// 版本正则：前三段 1~5 位，第四段 1~8 位日期戳；\A..\z 整串匹配，不做 trimmed()，
// 前导零/空白/BOM/尾随垃圾全部拒绝（与 VersionChecker 一期正则同语义，仅第四段放宽）。
const QRegularExpression &versionPattern()
{
  static const QRegularExpression p(QStringLiteral(
      "\\A(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,7})\\z"));
  return p;
}

const QRegularExpression &sha256Pattern()
{
  static const QRegularExpression p(QStringLiteral("\\A[0-9a-fA-F]{64}\\z"));
  return p;
}

void reject(QString *reason, const QString &text)
{
  if (reason)
    *reason = text;
}

} // namespace

bool Manifest::parse(const QByteArray &raw, Manifest *out, QString *rejectReason)
{
  // 防线 1：BOM 前缀一律 fail-safe（AC-04-2 第 4 条）。
  if (raw.startsWith(QByteArray::fromHex("efbbbf"))) {
    reject(rejectReason, QStringLiteral("manifest: BOM-prefixed response"));
    return false;
  }

  // 防线 2：响应体上限 64KB（AC-04-2 第 3 条：65537 字节被拒）。
  if (raw.isEmpty() || raw.size() > kMaxManifestResponseBytes) {
    reject(rejectReason, QStringLiteral("manifest: response oversized"));
    return false;
  }

  // 防线 3：QJsonDocument 严格解析，parse error 一律拒绝。
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    reject(rejectReason, QStringLiteral("manifest: invalid json"));
    return false;
  }
  const QJsonObject root = doc.object();

  // 防线 4：四个必填字段存在性。缺 sha256 时原因串必须与 AC-04-2 第 1 条逐字一致。
  static const char *const kRequired[] = {"version", "packageUrl", "sha256", "size"};
  for (const char *key : kRequired) {
    if (!root.contains(QString::fromLatin1(key))) {
      // 特判 sha256：AC-04-2 明确要求 "manifest: missing field sha256"。
      if (QByteArray(key) == QByteArray("sha256"))
        reject(rejectReason, QStringLiteral("manifest: missing field sha256"));
      else
        reject(rejectReason, QStringLiteral("manifest: missing field %1").arg(QString::fromLatin1(key)));
      return false;
    }
  }

  // 防线 5：字段类型严格（AC-04-2 第 2 条：version 为数字时原因串逐字一致）。
  // 顺序：先集中做类型判定，保证「类型错」优先于「取值错」命中正确的原因串。
  const QJsonValue vVersion = root.value(QStringLiteral("version"));
  const QJsonValue vUrl = root.value(QStringLiteral("packageUrl"));
  const QJsonValue vSha = root.value(QStringLiteral("sha256"));
  const QJsonValue vSize = root.value(QStringLiteral("size"));
  if (!vVersion.isString() || !vUrl.isString() || !vSha.isString() || !vSize.isDouble()) {
    reject(rejectReason, QStringLiteral("manifest: field type mismatch"));
    return false;
  }

  // 防线 6：version 取值走 8 位正则（用户锁定 scheme）。
  const QString version = vVersion.toString();
  if (!versionPattern().match(version).hasMatch()) {
    reject(rejectReason, QStringLiteral("manifest: invalid version"));
    return false;
  }

  // 防线 7：sha256 必须 64 位十六进制。
  const QByteArray sha = vSha.toString().toUtf8();
  if (!sha256Pattern().match(QString::fromUtf8(sha)).hasMatch()) {
    reject(rejectReason, QStringLiteral("manifest: invalid sha256"));
    return false;
  }

  // 防线 8：size 必须是正整数（QJsonValue::Double 承载整数；拒绝 0 / 负数 / 小数）。
  const double sizeDouble = vSize.toDouble();
  const qint64 sizeInt = static_cast<qint64>(sizeDouble);
  if (sizeDouble <= 0.0 || static_cast<double>(sizeInt) != sizeDouble) {
    reject(rejectReason, QStringLiteral("manifest: invalid size"));
    return false;
  }

  // 防线 9：packageUrl 仅 https + 非空 host + 无 query/fragment/userinfo（R-06 / AC-04-5）。
  const QUrl url(vUrl.toString());
  if (!url.isValid() || url.scheme() != QStringLiteral("https") || url.host().isEmpty() || url.hasQuery() ||
      url.hasFragment() || !url.userInfo().isEmpty()) {
    reject(rejectReason, QStringLiteral("manifest: refused packageUrl"));
    return false;
  }

  // 可选字段（防线 9 之后、构造 parsed 之前）：阈值只接受合法四段版本号。
  // 缺失 / JSON null / 非字符串 / 正则不匹配一律留空且绝不 return false：
  // 这是可选字段，脏数据不能让整份 manifest 作废（四个必填字段的校验顺序与原因串保持不变）。
  QString minSupportedVersion;
  const QJsonValue vMinSupported = root.value(QStringLiteral("minSupportedVersion"));
  if (vMinSupported.isString() && versionPattern().match(vMinSupported.toString()).hasMatch()) {
    minSupportedVersion = vMinSupported.toString();
    qInfo().noquote() << QStringLiteral("manifest: minSupportedVersion accepted -> %1").arg(minSupportedVersion);
  } else {
    // 不含字段值，只记字段名与忽略结论，便于排查且不泄露任何隐私数据。
    qInfo().noquote() << QStringLiteral("manifest: minSupportedVersion ignored (absent, non-string or invalid format), fail-open");
  }

  Manifest parsed;
  parsed.version = version;
  parsed.packageUrl = url;
  parsed.sha256 = sha;
  parsed.size = sizeInt;
  parsed.minSupportedVersion = minSupportedVersion;
  const QJsonValue vNotes = root.value(QStringLiteral("releaseNotes"));
  if (vNotes.isString())
    parsed.releaseNotes = vNotes.toString();

  if (out)
    *out = parsed;
  reject(rejectReason, QString());
  return true;
}
