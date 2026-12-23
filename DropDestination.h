/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QPoint>
#include <QString>
#include <QStringList>

namespace deskflow::gui {

/**
 * 「鼠标松开手的那块地方」相关的能力：
 *  - folderPathUnderCursor()：光标下面是桌面还是某个资源管理器窗口，返回它对应的文件夹路径
 *  - placeItemsAtPoint()：把刚落地的文件图标摆到该点（资源管理器允许时）
 */
QString folderPathUnderCursor();

bool placeItemsAtPoint(const QString &folderPath, const QStringList &fileNames, const QPoint &screenPoint);

QString desktopFolderPath();

/**
 * 光标点下面那个资源管理器窗口（或桌面）里当前“被选中的文件”的完整路径。
 * 用于「按住文件往屏幕边拖」时立刻知道用户到底在拖什么，不用等 OLE 松手。
 */
QStringList selectedPathsAtPoint(const QPoint &screenPoint);

/**
 * 光标点下面是否真的压在一个已选中的图标上（用于判断“确实按在文件上拖”，避免框选误触）。
 */
bool pressedOnSelectedItem(const QPoint &screenPoint);

} // namespace deskflow::gui
