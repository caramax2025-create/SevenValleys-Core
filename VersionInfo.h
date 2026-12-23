/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 - 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2025 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

const auto kVersion = "1.27.75.20261217";
const auto kVersionGitSha = "";

// 七谷智能对外品牌版本号：按发版递增，当前 V3.57（每次发版手工改这一行）。
// 内部版本（kVersion / MSI ProductVersion）仍为 4 段；tweak 段按 UTC 构建日期戳（YYYYMMDD）自动生成，
// 同一天一致、跨天不同，既满足「每次构建版本号自动更新」，又保持 4 段递增避免 MSI 判定降级拒绝覆盖安装。
const auto kBrandVersion = "V3.57";

const auto kDisplayVersion = 20261217
                           ? "1.27.75.20261217 ()"
                           : "1.27.75";
