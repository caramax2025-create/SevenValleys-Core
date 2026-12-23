/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 二期升级引擎：ZIP slip 防线 + 安全解包（P2 §3.2 / §6.3 / AC-10）。
 */

#pragma once

#include <QString>

/**
 * @brief 校验一个 ZIP 条目名是否安全（ZIP slip 六条防线）。
 * 校验前先把反斜杠统一为正斜杠；命中任一防线返回 false 并写入 reason。
 * 拒绝时日志由调用方输出："zip slip refused: <原始条目路径>"（AC-10-1）。
 */
bool safeArchiveEntry(const QString &rawName, QString *reason = nullptr);

/**
 * @brief 两阶段解包：先全量校验所有条目路径，全部合法才写文件。
 * 命中任一恶意条目 → 整包拒绝、零写出（AC-10-3 / AC-10-4）。
 * @param zipPath    本地缓存 ZIP 包路径
 * @param targetDir  解包目标目录（调用方保证为系统 temp 子目录）
 * @param rejectReason 拒绝原因（含被拒原始路径）
 * @return true=全部条目安全且解包成功；false=任一防线命中或读取失败。
 */
bool extractArchiveAll(const QString &zipPath, const QString &targetDir, QString *rejectReason = nullptr);
