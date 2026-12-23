/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "PendingState.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLoggingCategory>
#include <QStringList>

namespace {
// 字段白名单键名（不得出现其它键）。
constexpr auto kTargetExe = "targetExe";
constexpr auto kCoreExe = "coreExe";
constexpr auto kSourceDir = "sourceDir";
constexpr auto kVersion = "version";
constexpr auto kSha256 = "sha256";
constexpr auto kMode = "mode";
constexpr auto kResultOk = "resultOk";
constexpr auto kResultReason = "resultReason";
constexpr auto kResultVersion = "resultVersion";

/** 四段纯数字版本号校验：卡旧版检测不得把非法值误判为「记录版本更高」。 */
bool isFourPartVersion(const QString &v)
{
  const QStringList parts = v.split(QLatin1Char('.'));
  if (parts.size() != 4)
    return false;
  for (const QString &part : parts) {
    if (part.isEmpty() || part.size() > 8)
      return false;
    bool ok = false;
    part.toInt(&ok);
    if (!ok)
      return false;
    for (QChar c : part) {
      if (!c.isDigit())
        return false;
    }
  }
  return true;
}

QJsonObject loadRoot()
{
  QFile f(PendingState::stateFilePath());
  if (!f.open(QIODevice::ReadOnly)) {
    // 文件存在但打不开也是损坏形态之一（AC-07-3）：给出可检索日志，文件缺失属正常首次启动。
    if (f.exists())
      qWarning().noquote() << QStringLiteral("update-state invalid parse: cannot open state file");
    return QJsonObject();
  }
  QJsonParseError parseError;
  const QByteArray raw = f.readAll();
  const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    // AC-07-3：日志同时含 update-state 与 invalid/parse，三份损坏形态可互相区分。
    qWarning().noquote() << QStringLiteral("update-state invalid parse: %1 (size=%2)")
                                .arg(parseError.errorString())
                                .arg(raw.size());
    return QJsonObject();
  }
  return doc.object();
}

bool saveRoot(const QJsonObject &root, QString *error)
{
  QFile f(PendingState::stateFilePath());
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    if (error)
      *error = QStringLiteral("cannot open update-state.json for write");
    return false;
  }
  if (f.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) < 0) {
    if (error)
      *error = QStringLiteral("cannot write update-state.json");
    return false;
  }
  return true;
}
} // namespace

QString PendingState::stateFilePath()
{
  return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("update-state.json"));
}

bool PendingState::read(QString *error)
{
  const QJsonObject root = loadRoot();
  if (root.isEmpty()) {
    if (error)
      *error = QStringLiteral("no pending state");
    return false;
  }
  // 必须存在完整白名单字段才视为有效 pending。
  const QStringList required = {QString::fromLatin1(kTargetExe), QString::fromLatin1(kCoreExe), QString::fromLatin1(kSourceDir),
                                QString::fromLatin1(kVersion),   QString::fromLatin1(kSha256),   QString::fromLatin1(kMode)};
  for (const QString &key : required) {
    if (!root.contains(key)) {
      if (error)
        *error = QStringLiteral("incomplete pending state");
      return false;
    }
  }

  PendingState tmp;
  tmp.targetExe = root.value(QString::fromLatin1(kTargetExe)).toString();
  tmp.coreExe = root.value(QString::fromLatin1(kCoreExe)).toString();
  tmp.sourceDir = root.value(QString::fromLatin1(kSourceDir)).toString();
  tmp.version = root.value(QString::fromLatin1(kVersion)).toString();
  tmp.sha256 = root.value(QString::fromLatin1(kSha256)).toString().toUtf8();
  tmp.mode = root.value(QString::fromLatin1(kMode)).toString();
  tmp.resultOk = root.value(QString::fromLatin1(kResultOk)).toString();
  tmp.resultReason = root.value(QString::fromLatin1(kResultReason)).toString();
  tmp.resultVersion = root.value(QString::fromLatin1(kResultVersion)).toString();

  *this = tmp;
  return true;
}

bool PendingState::writePending(const PendingState &state, QString *error)
{
  QJsonObject root = loadRoot();
  root.insert(QString::fromLatin1(kTargetExe), state.targetExe);
  root.insert(QString::fromLatin1(kCoreExe), state.coreExe);
  root.insert(QString::fromLatin1(kSourceDir), state.sourceDir);
  root.insert(QString::fromLatin1(kVersion), state.version);
  root.insert(QString::fromLatin1(kSha256), QString::fromUtf8(state.sha256));
  root.insert(QString::fromLatin1(kMode), state.mode.isEmpty() ? QStringLiteral("replace") : state.mode);
  return saveRoot(root, error);
}

bool PendingState::writeResult(bool ok, const QString &version, const QString &reason, QString *error)
{
  QJsonObject root = loadRoot();
  root.insert(QString::fromLatin1(kResultOk), ok ? QStringLiteral("true") : QStringLiteral("false"));
  root.insert(QString::fromLatin1(kResultVersion), version);
  root.insert(QString::fromLatin1(kResultReason), reason);
  return saveRoot(root, error);
}

bool PendingState::readResult(QString *version, QString *reason, QString *error)
{
  const QJsonObject root = loadRoot();
  if (!root.contains(QString::fromLatin1(kResultOk))) {
    if (error)
      *error = QStringLiteral("no result state");
    return false;
  }
  const QJsonValue versionValue = root.value(QString::fromLatin1(kResultVersion));
  const QString versionText = versionValue.toString();
  // resultOk 存在但 resultVersion 缺失/非四段数字：静默跳过卡旧版检测，但留下可检索日志。
  if (!isFourPartVersion(versionText)) {
    qWarning().noquote() << QStringLiteral("update-state invalid resultVersion parse: %1")
                                .arg(versionValue.isString() ? versionText : QStringLiteral("<missing-or-non-string>"));
    if (error)
      *error = QStringLiteral("invalid resultVersion in update-state");
  }
  if (version)
    *version = versionText;
  if (reason)
    *reason = root.value(QString::fromLatin1(kResultReason)).toString();
  // 既有返回语义不变：只看 resultOk，不因版本字段非法而改变 false/true 的含义。
  return root.value(QString::fromLatin1(kResultOk)).toString() == QStringLiteral("true");
}

void PendingState::clearPending()
{
  QJsonObject root = loadRoot();
  for (const char *key : {kTargetExe, kCoreExe, kSourceDir, kVersion, kSha256, kMode})
    root.remove(QString::fromLatin1(key));
  saveRoot(root, nullptr);
}

void PendingState::clearResult()
{
  QJsonObject root = loadRoot();
  for (const char *key : {kResultOk, kResultReason, kResultVersion})
    root.remove(QString::fromLatin1(key));
  saveRoot(root, nullptr);
}
