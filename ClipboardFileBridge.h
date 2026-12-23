/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QStringList>

class QTimer;

namespace deskflow::gui {

/**
 * @brief 监听本机剪贴板中的「文件」复制（CF_HDROP），并把收到的文件重新放回剪贴板。
 *
 * 用于实现「A 电脑 Ctrl+C 复制文件，B 电脑 Ctrl+V 直接粘贴」的体验：
 *  - filesCopied()：本机用户在资源管理器里复制了文件/文件夹时发出（已过滤本程序自己写入的内容）。
 *  - setFilesToClipboard()：把文件写入本机剪贴板（CF_HDROP），使资源管理器可直接粘贴。
 *
 * 与 Deskflow 原生剪贴板通道互不干扰：只在 CF_HDROP（文件）场景工作，文本/图片仍走原生同步。
 */
class ClipboardFileBridge : public QObject
{
  Q_OBJECT

public:
  explicit ClipboardFileBridge(QObject *parent = nullptr);
  ~ClipboardFileBridge() override;

  void start();

  /** 把一组文件写入本机剪贴板，使其在资源管理器里 Ctrl+V 可粘贴。返回是否成功。 */
  bool setFilesToClipboard(const QStringList &paths);

Q_SIGNALS:
  void filesCopied(const QStringList &paths);

private:
  void poll();

  QTimer *m_timer = nullptr;
  quint32 m_lastSequence = 0;
  QStringList m_guardPaths;
  qint64 m_guardUntil = 0;
};

} // namespace deskflow::gui
