/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 - 2026 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2025 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

// 产品显示名：七谷智能。这里使用 UTF-8 字节转义，避免 VS 源文件代码页差异导致乱码
const auto kAppName = "\xE4\xB8\x83\xE8\xB0\xB7\xE6\x99\xBA\xE8\x83\xBD";
const auto kAppId = "deskflow";
const auto kAppDescription = "Keyboard and mouse sharing utility";
const auto kDaemonBinName = "SevenValleys-daemon";
const auto kDaemonIpcName = "deskflow-daemon";
// Windows 服务名（须与 MSI 的 ServiceInstall Name 一致；不能用中文以免 SCM 查询困难）
const auto kServiceName = "SevenValleys";
const auto kRevFqdnName = "com.sevenvalleys.SevenValleys";

const auto kCopyright = //
    "Copyright (C) 2026 Seven Valleys Intelligent Technology\n"
    "Copyright (C) 2012-2025 Synergy App Ltd\n"
    "Copyright (C) 2009-2012 Nick Bolton\n"
    "Copyright (C) 2002-2009 Chris Schoeneman";

const auto kCoreBinName = "SevenValleys-core.exe";
const auto kCoreIpcName = "deskflow-core";
// IPC v1（闭源客户端/控制台接入开源内核的公开协议）独立管道名，与 legacy 协议并存。
const auto kCoreIpcV1Name = "deskflow-core-ipc-v1";

const auto kServerGridHeight = 3;
const auto kServerGridWidth = 5;

#ifdef _WIN32

// clang-format off
const auto kWindowsRuntimeMajor = 14;
const auto kWindowsRuntimeMinor = 44;
// clang-format on

constexpr auto kAppNameW = L"\u4E03\u8C37\u667A\u80FD";
constexpr auto kCloseEventName = L"Global\\SevenValleysClose";
constexpr auto kSendSasEventName = L"Global\\SevenValleysSendSAS";

#endif
