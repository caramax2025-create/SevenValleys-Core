/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "transfer/ClipboardFileBridge.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QTimer>
#include <QtGlobal>

#include <cwchar>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstring>
#endif

namespace deskflow::gui {

#ifdef Q_OS_WIN
namespace {

// DROPFILES 结构（与 shellapi.h 中的定义一致，此处自行定义以避开额外依赖）
struct SVDropFiles
{
  DWORD pFiles; // 文件列表相对本结构起始的偏移
  POINT pt;     // 拖放发生的屏幕坐标（粘贴场景无用）
  BOOL fNC;
  BOOL fWide; // TRUE 表示文件列表是宽字符
};

// 本程序写入剪贴板时打上的标记，用来避免「自己写→自己再发」的死循环
UINT markerFormat()
{
  static const UINT fmt = RegisterClipboardFormatW(L"SevenValleys FileBridge");
  return fmt;
}

QStringList readClipboardFiles()
{
  QStringList out;
  if (!IsClipboardFormatAvailable(CF_HDROP))
    return out;
  if (!OpenClipboard(nullptr))
    return out;

  if (HANDLE handle = GetClipboardData(CF_HDROP)) {
    if (const auto *raw = static_cast<const char *>(GlobalLock(handle))) {
      const auto *df = reinterpret_cast<const SVDropFiles *>(raw);
      if (df->fWide) {
        const auto *p = reinterpret_cast<const wchar_t *>(raw + df->pFiles);
        while (*p) {
          out << QString::fromWCharArray(p);
          p += wcslen(p) + 1;
        }
      }
      GlobalUnlock(handle);
    }
  }

  CloseClipboard();
  return out;
}

} // namespace
#endif

ClipboardFileBridge::ClipboardFileBridge(QObject *parent) : QObject(parent)
{
}

ClipboardFileBridge::~ClipboardFileBridge()
{
  if (m_timer) {
    m_timer->stop();
    delete m_timer;
    m_timer = nullptr;
  }
}

void ClipboardFileBridge::start()
{
#ifdef Q_OS_WIN
  if (m_timer)
    return;
  m_lastSequence = GetClipboardSequenceNumber();
  m_timer = new QTimer(this);
  m_timer->setInterval(500);
  connect(m_timer, &QTimer::timeout, this, [this] { poll(); });
  m_timer->start();
#endif
}

void ClipboardFileBridge::poll()
{
#ifdef Q_OS_WIN
  // 兜底：刚写入的文件剪贴板若被原生剪贴板同步清空，短时间内重新写回
  if (!m_guardPaths.isEmpty()) {
    if (QDateTime::currentMSecsSinceEpoch() > m_guardUntil) {
      m_guardPaths.clear();
    } else if (!IsClipboardFormatAvailable(CF_HDROP) &&
               !IsClipboardFormatAvailable(CF_UNICODETEXT) &&
               !IsClipboardFormatAvailable(CF_TEXT) &&
               !IsClipboardFormatAvailable(CF_OEMTEXT)) {
      // 七谷修复:只有"文件没了、文本也没了"才补写文件。
      // 补上 CF_TEXT/CF_OEMTEXT 判断,避免用户复制纯 ANSI 文本时被误判为空、
      // 回写文件覆盖掉刚复制的文字。
      const qint64 until = m_guardUntil;
      if (!setFilesToClipboard(m_guardPaths))
        m_guardPaths.clear();
      // 补写不延长保护窗口，避免和原生同步无限拉锯
      m_guardUntil = until;
      return;
    }
  }

  const DWORD sequence = GetClipboardSequenceNumber();
  if (sequence == m_lastSequence)
    return;
  m_lastSequence = sequence;

  if (!IsClipboardFormatAvailable(CF_HDROP))
    return;
  // 本程序自己写进去的内容，不再回传
  if (IsClipboardFormatAvailable(markerFormat()))
    return;

  const auto files = readClipboardFiles();
  if (!files.isEmpty())
    Q_EMIT filesCopied(files);
#endif
}

bool ClipboardFileBridge::setFilesToClipboard(const QStringList &paths)
{
#ifdef Q_OS_WIN
  QStringList valid;
  for (const auto &path : paths) {
    const QFileInfo info(path);
    if (info.exists())
      valid << QDir::toNativeSeparators(info.absoluteFilePath());
  }
  if (valid.isEmpty())
    return false;

  // 构造 CF_HDROP 数据：DROPFILES 头 + 若干「以 \0 结尾的宽字符串」+ 结尾额外 \0
  QByteArray block;
  for (const auto &path : valid) {
    const auto wide = path.toStdWString();
    block.append(reinterpret_cast<const char *>(wide.c_str()), int(wide.size() * sizeof(wchar_t)));
    block.append('\0');
    block.append('\0');
  }
  block.append('\0');
  block.append('\0');

  const int headerSize = int(sizeof(SVDropFiles));
  const int total = headerSize + int(block.size());

  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, SIZE_T(total));
  if (!memory)
    return false;

  auto *df = static_cast<SVDropFiles *>(GlobalLock(memory));
  if (!df) {
    GlobalFree(memory);
    return false;
  }
  df->pFiles = DWORD(headerSize);
  df->pt.x = 0;
  df->pt.y = 0;
  df->fNC = FALSE;
  df->fWide = TRUE;
  memcpy(reinterpret_cast<char *>(df) + headerSize, block.constData(), size_t(block.size()));
  GlobalUnlock(memory);

  if (!OpenClipboard(nullptr)) {
    GlobalFree(memory);
    return false;
  }
  EmptyClipboard();

  // 所有权转移给系统，成功后再用 GlobalFree 会出错
  if (!SetClipboardData(CF_HDROP, memory)) {
    GlobalFree(memory);
    CloseClipboard();
    return false;
  }

  if (HGLOBAL markerMemory = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD))) {
    if (auto *value = static_cast<DWORD *>(GlobalLock(markerMemory))) {
      *value = 1;
      GlobalUnlock(markerMemory);
      if (!SetClipboardData(markerFormat(), markerMemory))
        GlobalFree(markerMemory);
    } else {
      GlobalFree(markerMemory);
    }
  }

  CloseClipboard();

  // 写入成功后，8 秒内若被原生同步清空则自动补写回去
  m_guardPaths = valid;
  m_guardUntil = QDateTime::currentMSecsSinceEpoch() + 8000;
  m_lastSequence = GetClipboardSequenceNumber();
  return true;
#else
  Q_UNUSED(paths)
  return false;
#endif
}

} // namespace deskflow::gui
