/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

class QWidget;

/// 配置类对话框共用的深色主题：与主界面深色仪表盘配色保持一致
class DialogTheme
{
public:
  /// 给对话框及其全部子控件套上深色配色，可重复调用
  static void apply(QWidget *widget);
};
