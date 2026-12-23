/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * ZIP slip 防线 + 最小 ZIP 条目读取器。
 *
 * U-4 决策：工程无 minizip、无 system zlib（vcpkg 仅 openssl）。Qt 6.9.3 内置 zlib 1.3.1，
 * 从 Qt6Core.dll 导出 z_inflateInit2_/z_inflate/z_inflateEnd 等，并提供 <QtZlib/zlib.h>。
 * 因此自实现中央目录解析（读取“原始”条目名，避免 QZipReader::filePath 会裁剪前导 ./ 的假绿），
 * 解压复用 Qt zlib 的 raw deflate（inflateInit2(-MAX_WBITS)），零新增外部依赖。
 */

#include "Archive.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QList>
#include <QStringList>

#include <cstring> // memset

#include <QtZlib/zlib.h> // Qt bundled zlib；Z_PREFIX 已把 inflate* 映射为 z_inflate*

namespace {

constexpr quint32 kEocdSignature = 0x06054b50;
constexpr quint32 kCentralSignature = 0x02014b50;
constexpr quint32 kLocalSignature = 0x04034b50;
constexpr int kEocdMinSize = 22;
constexpr int kCentralHeaderSize = 46;
constexpr int kLocalHeaderSize = 30;
constexpr qsizetype kMaxComment = 65535;

// 单条目解压上限：大于程序包 200MB 上限即视为 zip bomb，拒绝（§6.4）。
constexpr qint64 kMaxUncompressedPerEntry = 256LL * 1024 * 1024;

quint16 readU16(const QByteArray &b, int off)
{
  if (off < 0 || off + 2 > b.size())
    return 0;
  return static_cast<quint16>(static_cast<quint8>(b.at(off))) | (static_cast<quint16>(static_cast<quint8>(b.at(off + 1))) << 8);
}

quint32 readU32(const QByteArray &b, int off)
{
  if (off < 0 || off + 4 > b.size())
    return 0;
  return static_cast<quint32>(static_cast<quint8>(b.at(off))) |
         (static_cast<quint32>(static_cast<quint8>(b.at(off + 1))) << 8) |
         (static_cast<quint32>(static_cast<quint8>(b.at(off + 2))) << 16) |
         (static_cast<quint32>(static_cast<quint8>(b.at(off + 3))) << 24);
}

struct ZipEntry
{
  QString rawName;   // 原始条目路径（未经任何裁剪），用于日志与安全判定
  quint16 method = 0; // 0=stored, 8=deflate
  quint32 compSize = 0;
  quint32 uncompSize = 0;
  quint32 localOffset = 0;
};

/** 读取 ZIP 中央目录，返回全部条目（rawName 保留原始字节解码）。失败返回 false。 */
bool readCentralDirectory(const QString &zipPath, QList<ZipEntry> *out)
{
  QFile file(zipPath);
  if (!file.open(QIODevice::ReadOnly))
    return false;
  const QByteArray all = file.readAll();
  if (all.size() < kEocdMinSize)
    return false;

  // 从尾部倒找 EOCD（0x06054b50）。
  const qsizetype searchFrom = qMax<qsizetype>(0, all.size() - (kEocdMinSize + kMaxComment));
  int eocd = -1;
  for (qsizetype i = all.size() - kEocdMinSize; i >= searchFrom; --i) {
    if (readU32(all, static_cast<int>(i)) == kEocdSignature) {
      eocd = static_cast<int>(i);
      break;
    }
  }
  if (eocd < 0)
    return false;

  const quint16 totalEntries = readU16(all, eocd + 10);
  const quint32 cdOffset = readU32(all, eocd + 16);
  if (cdOffset > static_cast<quint32>(all.size()))
    return false;

  int cursor = static_cast<int>(cdOffset);
  for (quint16 i = 0; i < totalEntries; ++i) {
    if (readU32(all, cursor) != kCentralSignature)
      return false;
    ZipEntry e;
    e.method = readU16(all, cursor + 10);
    e.compSize = readU32(all, cursor + 20);
    e.uncompSize = readU32(all, cursor + 24);
    const quint16 nameLen = readU16(all, cursor + 28);
    const quint16 extraLen = readU16(all, cursor + 30);
    const quint16 commentLen = readU16(all, cursor + 32);
    e.localOffset = readU32(all, cursor + 42);
    const QByteArray nameBytes = all.mid(cursor + kCentralHeaderSize, nameLen);
    // general purpose bit 11（UTF-8 名）在中央目录偏移 8；这里统一按 UTF-8 解码，
    // ASCII 名两种解码一致；非 ASCII 名以 UTF-8 为准（Python zipfile 默认置位）。
    const bool utf8 = (readU16(all, cursor + 8) & 0x0800) != 0;
    e.rawName = utf8 ? QString::fromUtf8(nameBytes) : QString::fromLocal8Bit(nameBytes);
    out->append(e);
    cursor += kCentralHeaderSize + nameLen + extraLen + commentLen;
    if (cursor > all.size())
      return false;
  }
  return true;
}

/** raw deflate 解压（复用 Qt 内置 zlib），expected 为中央目录声明的解压后大小。 */
QByteArray inflateRawDeflate(const QByteArray &compressed, qint64 expected)
{
  if (expected < 0 || expected > kMaxUncompressedPerEntry)
    return QByteArray();

  z_stream zs;
  memset(&zs, 0, sizeof(zs));
  // -MAX_WBITS = 原始 deflate（ZIP method 8 无 zlib 头）。
  if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
    return QByteArray();

  // 至少分配 1 字节，避免空流时 avail_out==0 触发 Z_BUF_ERROR。
  const int capacity = static_cast<int>(qMax<qint64>(expected, 1));
  QByteArray out(static_cast<qsizetype>(capacity), '\0');
  zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.constData()));
  zs.avail_in = static_cast<uInt>(compressed.size());
  zs.next_out = reinterpret_cast<Bytef *>(out.data());
  zs.avail_out = static_cast<uInt>(out.size());

  const int ret = inflate(&zs, Z_FINISH);
  inflateEnd(&zs);
  if (ret != Z_STREAM_END)
    return QByteArray(); // 解压失败 / 数据损坏，整包拒绝
  out.resize(static_cast<qsizetype>(zs.total_out));
  return out;
}

/** 从取出的文件数据中读取单个条目的解压后字节。 */
QByteArray readEntryData(const QString &zipPath, const ZipEntry &entry)
{
  QFile file(zipPath);
  if (!file.open(QIODevice::ReadOnly))
    return QByteArray();
  QByteArray head = file.read(kLocalHeaderSize);
  if (head.size() < kLocalHeaderSize || readU32(head, 0) != kLocalSignature)
    return QByteArray();
  // 定位到该条目的 local header。
  if (!file.seek(static_cast<qint64>(entry.localOffset)))
    return QByteArray();
  head = file.read(kLocalHeaderSize);
  if (head.size() < kLocalHeaderSize || readU32(head, 0) != kLocalSignature)
    return QByteArray();
  const quint16 nameLen = readU16(head, 26);
  const quint16 extraLen = readU16(head, 28);
  if (!file.seek(static_cast<qint64>(entry.localOffset) + kLocalHeaderSize + nameLen + extraLen))
    return QByteArray();
  const QByteArray compressed = file.read(static_cast<qint64>(entry.compSize));
  if (compressed.size() != static_cast<qsizetype>(entry.compSize))
    return QByteArray();

  if (entry.method == 0)
    return compressed; // stored
  if (entry.method == 8)
    return inflateRawDeflate(compressed, entry.uncompSize);
  return QByteArray(); // 不支持的压缩方法，整包拒绝
}

} // namespace

bool safeArchiveEntry(const QString &rawName, QString *reason)
{
  const auto fail = [reason](const QString &why) {
    if (reason)
      *reason = why;
    return false;
  };

  // 防线 0：空名。
  if (rawName.isEmpty())
    return fail(QStringLiteral("empty entry name"));

  // 统一反斜杠为正斜杠后再判（覆盖 sub\..\..\outside.txt 与 ..\ 形式）。
  const QString norm = QString(rawName).replace(QLatin1Char('\\'), QLatin1Char('/'));

  // 防线 2：绝对路径（/ 或 \ 开头）。
  if (norm.startsWith(QLatin1Char('/')) || rawName.startsWith(QLatin1Char('\\')))
    return fail(QStringLiteral("absolute path"));

  // 防线 4：UNC（// 或 \\ 开头）。
  if (norm.startsWith(QStringLiteral("//")))
    return fail(QStringLiteral("UNC path"));

  // 防线 3：盘符 ^[A-Za-z]:。
  if (norm.size() >= 2 && ((norm.at(0) >= QLatin1Char('A') && norm.at(0) <= QLatin1Char('Z')) ||
                           (norm.at(0) >= QLatin1Char('a') && norm.at(0) <= QLatin1Char('z'))) &&
      norm.at(1) == QLatin1Char(':'))
    return fail(QStringLiteral("drive letter"));

  // 防线 6：总长上限。
  if (norm.size() > 4096)
    return fail(QStringLiteral("path too long"));

  // 目录条目以单个结尾 '/' 标记（如 docs/）：去掉它再做段检查，避免把合法的目录标记
  // 误判为「空段」。去掉后再出现空段（如 a//b）仍会被下面的 KeepEmptyParts 校验拒绝。
  const QString check = (norm.size() > 1 && norm.endsWith(QLatin1Char('/'))) ? norm.chopped(1) : norm;

  // 防线 1 + 5：逐段拒绝 .. / . / 空段；防线 6：单段超长 255。
  for (const QString &seg : check.split(QLatin1Char('/'), Qt::KeepEmptyParts)) {
    if (seg.isEmpty())
      return fail(QStringLiteral("empty segment"));
    if (seg == QLatin1String(".."))
      return fail(QStringLiteral("parent segment"));
    if (seg == QLatin1String("."))
      return fail(QStringLiteral("dot segment"));
    if (seg.size() > 255)
      return fail(QStringLiteral("segment too long"));
  }

  if (reason)
    reason->clear();
  return true;
}

bool extractArchiveAll(const QString &zipPath, const QString &targetDir, QString *rejectReason)
{
  QList<ZipEntry> entries;
  if (!readCentralDirectory(zipPath, &entries)) {
    if (rejectReason)
      *rejectReason = QStringLiteral("zip: cannot read central directory");
    return false;
  }

  // 阶段一：全量校验所有条目路径（含目录条目）。命中任一即整包拒绝、零写出。
  for (const ZipEntry &e : entries) {
    QString why;
    if (!safeArchiveEntry(e.rawName, &why)) {
      qWarning().noquote() << QStringLiteral("zip slip refused:") << e.rawName << why;
      if (rejectReason)
        *rejectReason = QStringLiteral("zip slip refused: %1 (%2)").arg(e.rawName, why);
      return false;
    }
  }

  // 目标根目录规范化 + confinement 基准。
  const QString canonicalRoot = QDir(targetDir).canonicalPath().isEmpty()
                                    ? QDir::cleanPath(targetDir)
                                    : QDir(targetDir).canonicalPath();
  if (canonicalRoot.isEmpty()) {
    if (rejectReason)
      *rejectReason = QStringLiteral("zip: bad target dir");
    return false;
  }
  QDir().mkpath(targetDir);

  // 阶段二：全部合法才写文件。
  for (const ZipEntry &e : entries) {
    const QString norm = QString(e.rawName).replace(QLatin1Char('\\'), QLatin1Char('/'));
    const bool isDir = norm.endsWith(QLatin1Char('/'));
    const QString rel = isDir ? norm.chopped(1) : norm;
    if (rel.isEmpty())
      continue;

    const QString absTarget = QDir::cleanPath(canonicalRoot + QLatin1Char('/') + rel);
    // confinement：目标必须位于 targetDir 内（防御性二次确认）。
    if (!absTarget.startsWith(canonicalRoot + QLatin1Char('/'))) {
      qWarning().noquote() << QStringLiteral("zip slip refused:") << e.rawName << QStringLiteral("confinement");
      if (rejectReason)
        *rejectReason = QStringLiteral("zip slip refused: %1 (confinement)").arg(e.rawName);
      return false;
    }

    if (isDir) {
      QDir().mkpath(absTarget);
      continue;
    }

    const QByteArray data = readEntryData(zipPath, e);
    if (data.isEmpty() && e.uncompSize != 0) {
      if (rejectReason)
        *rejectReason = QStringLiteral("zip: failed to read entry %1").arg(e.rawName);
      return false;
    }
    QDir().mkpath(QFileInfo(absTarget).absolutePath());
    QFile out(absTarget);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
      if (rejectReason)
        *rejectReason = QStringLiteral("zip: failed to write entry %1").arg(e.rawName);
      return false;
    }
    out.close();
  }

  if (rejectReason)
    rejectReason->clear();
  return true;
}
