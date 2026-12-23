/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Backup.h"

#include "Verifier.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>

QString Backup::backupPath(const QString &exePath)
{
  return exePath + QStringLiteral(".bak");
}

bool Backup::backup(const QString &exePath)
{
  const QString bak = backupPath(exePath);
  QFile src(exePath);
  if (!src.exists())
    return false;

  // 覆盖旧 .bak（固定 1 份，R-13）。
  if (QFile::exists(bak) && !QFile::remove(bak))
    return false;
  if (!src.copy(bak))
    return false;

  // 逐字节校验：.bak 的 SHA256 必须等于原 exe。
  const QByteArray srcHash = Verifier::sha256OfFile(exePath);
  const QByteArray bakHash = Verifier::sha256OfFile(bak);
  if (srcHash.isEmpty() || srcHash != bakHash) {
    QFile::remove(bak);
    return false;
  }
  qInfo().noquote() << QStringLiteral("backup created") << bak;
  return true;
}

bool Backup::rollback(const QString &exePath)
{
  const QString bak = backupPath(exePath);
  QFile bakFile(bak);
  if (!bakFile.exists())
    return false;

  const QByteArray bakHash = Verifier::sha256OfFile(bak);
  if (bakHash.isEmpty())
    return false;

  // 逐字节覆盖回目标 exe（先删后 copy，避免 rename 覆盖在 Windows 上的占用问题）。
  if (QFile::exists(exePath) && !QFile::remove(exePath))
    return false;
  if (!bakFile.copy(exePath))
    return false;

  const QByteArray restoredHash = Verifier::sha256OfFile(exePath);
  if (restoredHash.isEmpty() || restoredHash != bakHash)
    return false;

  qWarning().noquote() << QStringLiteral("rollback: restored from backup") << exePath;
  return true;
}
