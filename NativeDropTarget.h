/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QPoint>
#include <QStringList>
#include <functional>

namespace deskflow::gui {

/**
 * 原生 OLE 拖放目标（RegisterDragDrop）。
 *
 * Qt 自己在 ToolTip/无焦点窗口上不一定能被资源管理器认成拖放目标，
 * 所以这里直接注册 IDropTarget，保证“资源管理器拖出来的文件”能被收到。
 */
using NativeDropHandler = std::function<void(const QStringList &paths, const QPoint &globalPos)>;

/** 返回 RegisterDragDrop 的 HRESULT（>=0 表示成功），便于日志诊断 */
long installNativeDropTarget(void *hwnd, NativeDropHandler onEnter, NativeDropHandler onDrop, std::function<void()> onLeave);

void removeNativeDropTarget(void *hwnd);

} // namespace deskflow::gui
