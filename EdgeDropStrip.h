/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QElapsedTimer>
#include <QPoint>
#include <QStringList>
#include <QWidget>

class QTimer;

namespace deskflow::gui {

/**
 * @brief 跨屏拖拽的「边缘投放带」。
 *
 * 交互目标（对齐 ShareMouse 的手感）：
 *  1. 在本机资源管理器里按住文件拖到屏幕边缘；
 *  2. 边缘出现一条投放带，光标带着文件进入投放带后，文件**自动**发往对端（不用松手等确认）；
 *  3. 对端把文件落到桌面上（“鼠标松手的那块地方”），可直接使用。
 *
 * 实现要点：Windows 的 shell 拖拽是 OLE 本地拖放，Qt 自带的 drop 事件在
 * ToolTip / 无焦点窗口上不可靠，这里直接用 RegisterDragDrop 注册原生 IDropTarget，
 * 拿到 CF_HDROP 文件列表。窗口做成不透明、贴满整条屏幕边，命中率最高。
 */
class EdgeDropStrip : public QWidget
{
  Q_OBJECT

public:
  explicit EdgeDropStrip(QWidget *parent = nullptr);
  ~EdgeDropStrip() override;

  /** 贴到光标最近的那条屏幕边（右/左/上/下自动判断），铺满整条边 */
  void showNearCursor(const QPoint &globalPos);
  /** 拖拽结束/光标离开时收起 */
  void dismiss();

Q_SIGNALS:
  /** autoSend=true 表示是光标进入投放带后自动触发，false 表示用户松手投下 */
  void filesDropped(const QStringList &paths, bool autoSend);
  /** 投放带第一次出现（用于诊断日志） */
  void dragHovered();
  /** 诊断日志 */
  void logLine(const QString &text);

protected:
  void paintEvent(QPaintEvent *event) override;
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dropEvent(QDropEvent *event) override;

private:
  enum class Edge
  {
    Right,
    Left,
    Top,
    Bottom
  };

  void ensureDropTarget();
  void handleEnter(const QStringList &paths, const QPoint &pos);
  void handleDrop(const QStringList &paths, const QPoint &pos);
  void handleLeave();
  void triggerSend(bool autoSend);
  int distanceToEdge(const QPoint &globalPos) const;

  Edge m_edge = Edge::Right;
  bool m_hot = false;
  bool m_targetReady = false;
  void *m_nativeHandle = nullptr;
  /** 原生兜底窗口：Qt 的 Tool+透明窗口在部分机器上 RegisterDragDrop 会被判为无效句柄，
      这里自己 CreateWindowEx 一个几乎全透明的顶层窗口专门接 OLE 拖放 */
  void *m_overlay = nullptr;
  bool m_sent = false;
  QStringList m_paths;
  QPoint m_lastPos;
  QElapsedTimer m_hoverSince;
  /** 注册失败后的重试节流，避免 25ms 的定时器把日志刷满 */
  QElapsedTimer m_lastTry;
  QTimer *m_hoverTimer = nullptr;
};

} // namespace deskflow::gui
