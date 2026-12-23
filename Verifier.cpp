/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Verifier.h"

#include <QCryptographicHash>
#include <QFile>
#include <QLoggingCategory>

namespace {
// 分块读取，避免大文件（≤200MB）一次性入内存。
constexpr qint64 kChunkBytes = 1024 * 1024; // 1MB
}

QByteArray Verifier::sha256OfFile(const QString &path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return QByteArray();

  QCryptographicHash hash(QCryptographicHash::Sha256);
  QByteArray chunk;
  while (!file.atEnd()) {
    chunk = file.read(kChunkBytes);
    if (chunk.isEmpty())
      return QByteArray();
    hash.addData(chunk);
  }
  return hash.result().toHex(); // 64 位小写十六进制
}

bool Verifier::verify(const QString &path, const QByteArray &expectedHex, QByteArray *computedHexOut)
{
  const QByteArray expectedLower = expectedHex.toLower();
  const QByteArray computed = sha256OfFile(path);
  const QByteArray computedLower = computed.toLower();

  if (computedHexOut)
    *computedHexOut = computedLower;

  // AC-07-1 / AC-08-1：日志精确串 + 两个 64 位十六进制串（expected, computed）。
  if (!computed.isEmpty() && computedLower == expectedLower) {
    qInfo().noquote() << QStringLiteral("sha256 verify: pass") << QString::fromLatin1(expectedLower)
                      << QString::fromLatin1(computedLower);
    return true;
  }

  qWarning().noquote() << QStringLiteral("sha256 verify: fail") << QString::fromLatin1(expectedLower)
                       << QString::fromLatin1(computedLower);
  return false;
}
