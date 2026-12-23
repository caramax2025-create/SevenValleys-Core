/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

// important: this is used for settings paths on some platforms,
// and must not be a url. qt automatically converts this to reverse domain
// notation (rdn), e.g. org.sevenvalleys
const auto kOrgDomain = QStringLiteral("sevenvalleys.com");

const auto kUrlSourceQuery = QStringLiteral("source=gui");
const auto kUrlApp = QStringLiteral("https://%1").arg(kOrgDomain);
const auto kUrlHelp = QStringLiteral("%1/help?%2").arg(kUrlApp, kUrlSourceQuery);
const auto kUrlDownload = QStringLiteral("%1/download?%2").arg(kUrlApp, kUrlSourceQuery);
const auto kUrlWiki = QStringLiteral("%1/wiki?%2").arg(kUrlApp, kUrlSourceQuery);
// 一期协议启用时在此填 HTTPS update.txt 固定地址；留空则不发请求。
#ifdef SV_UPDATE_TEST
// 测试基线版：内置二期 manifest 检查地址（无 query，符合协议；鉴权 cookie 由请求层注入）。
const auto kUrlUpdateCheck = QStringLiteral("https://qigu-crossscreen-77280.app.workbuddy.host/manifest.json");
// 私有分享站固定鉴权 cookie（Max-Age 30 天，非用户隐私；仅测试版请求携带）。
const auto kUpdateSiteCookie = QStringLiteral("__wb_rsc=aac4b1c64cd1ab44344510f69968e183");
#else
const auto kUrlUpdateCheck = QString();
#endif

#if defined(Q_OS_LINUX)
const auto kUrlGnomeTrayFix = QStringLiteral("https://extensions.gnome.org/extension/615/appindicator-support/");
#endif
