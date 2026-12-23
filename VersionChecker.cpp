/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "VersionChecker.h"

#include "common/Settings.h"
#include "common/UrlConstants.h"
#include "common/VersionInfo.h"
#include "gui/updater/Manifest.h"

#include <QByteArray>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>

VersionChecker::VersionChecker(QObject *parent) : QObject(parent), m_network{new QNetworkAccessManager(this)}
{
  connect(m_network, &QNetworkAccessManager::finished, this, &VersionChecker::replyFinished, Qt::UniqueConnection);
}

void VersionChecker::checkLatest() const
{
  const QString url = Settings::value(Settings::Gui::UpdateCheckUrl).toString();
  // 七谷智能：URL 为空表示禁用更新检查，直接返回，不发起任何网络请求。
  if (url.isEmpty()) {
    qDebug("version check is disabled, no url configured");
    return;
  }

  // 一期协议显式防线：只接受无 query 的 HTTPS 绝对地址，且必须有 host。
  const QUrl updateUrl(url);
  if (!updateUrl.isValid() || updateUrl.scheme() != QStringLiteral("https") || updateUrl.host().isEmpty() ||
      updateUrl.hasQuery()) {
    qWarning() << "version check: refused update URL (require https, non-empty host, no query)";
    return;
  }

  qDebug("checking for updates at: %s", qPrintable(url));
  auto request = QNetworkRequest(updateUrl);
  // 禁止跨站重定向：SameOriginRedirectPolicy 仅允许同 scheme/host/port 跳转。
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
  // 一期请求头收敛：只声明产品名/版本/语言大类，不带设备 ID、用户名、配置路径或认证头。
  const auto userAgent = QStringLiteral("SevenValleys/%1 (Windows)").arg(QString::fromUtf8(kVersion));
  request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
  request.setRawHeader("X-Deskflow-Version", kVersion);
  // 只发语言大类（如 zh / en），不发 zh_CN 这类完整 locale 组合。
  const auto language = QLocale::system().name().section('_', 0, 0).section('-', 0, 0).toUtf8();
  request.setRawHeader("X-Deskflow-Language", language);
#ifdef SV_UPDATE_TEST
  // 测试基线版专用：私有分享站的匿名鉴权 cookie（分享链接自带，非用户隐私）。
  // 正式版不带此段，请求头白名单三件套不变。
  request.setRawHeader("Cookie", kUpdateSiteCookie.toUtf8());
#endif
  m_network->get(request);
}

void VersionChecker::replyFinished(QNetworkReply *reply)
{
  const auto httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (reply->error() != QNetworkReply::NoError) {
    qWarning("version check server error: %s", qPrintable(reply->errorString()));
    qWarning("error checking for updates, http status: %d", httpStatus);
    reply->deleteLater();
    return;
  }

  qDebug("version check server success, http status: %d", httpStatus);

  // 一期协议：响应体只接受纯文本四段版本号，总长受限；空/超长/BOM 一律 fail-safe。
  constexpr int kMaxVersionResponseBytes = 64; // 合法版本最长 5*3+8+3=26 字节，留足余量。
  const QByteArray raw = reply->readAll();
  reply->deleteLater();

  // ── 二期 §2.4 双协议分流 ──────────────────────────────────────────────
  // BOM 一律 fail-safe；字符串日志满足 AC-04-2「manifest: BOM-prefixed response」。
  if (raw.startsWith(QByteArray::fromHex("efbbbf"))) {
    qWarning("manifest: BOM-prefixed response");
    return;
  }

  // trim 后首字符为 '{' 视为二期 JSON manifest，否则走一期纯文本比较（一期链路零改动）。
  const QByteArray trimmed = raw.trimmed();
  if (!trimmed.isEmpty() && trimmed.front() == '{') {
    constexpr int kMaxManifestResponseBytes = 65536; // 64KB 上限（AC-04-3）。
    if (raw.size() > kMaxManifestResponseBytes) {
      qWarning("manifest: response oversized");
      return;
    }
    Manifest manifest;
    QString rejectReason;
    if (!Manifest::parse(trimmed, &manifest, &rejectReason)) {
      qWarning().noquote() << rejectReason; // 各拒绝原因串由 Manifest::parse 输出，逐字对齐 AC-04-2。
      return;
    }
    // 版本比较：仅当 manifest 版本高于当前版本才提示，避免已是最新版仍反复弹升级。
    // 一期纯文本分支用 compareVersions；二期 manifest 走同一套四段比较语义。
    const int cmp = compareVersions(QString::fromUtf8(kVersion), manifest.version);
    if (cmp <= 0) {
      qDebug().noquote() << QStringLiteral("manifest version %1 is not newer than current %2, ignored")
                                .arg(manifest.version, QString::fromUtf8(kVersion));
      return;
    }
    // 校验通过仅发信号：不下载、不写盘（AC-03-3）；不发 updateFound 以免新版本双弹窗。
    Q_EMIT manifestReady(manifest);
    return;
  }
  // ── 一期纯文本分支（保持原有校验/正则/比较逻辑）────────────────────────

  if (raw.isEmpty() || raw.size() > kMaxVersionResponseBytes) {
    qWarning() << "version check: empty, oversized or BOM-prefixed response, ignored";
    return;
  }

  const QString newestVersion = QString::fromUtf8(raw);
  // 用 \A...\z 强制整串匹配（不用 $：它会放过尾部换行/垃圾），不做 trimmed()。
  // 四段纯数字、前三段 1~5 位、第四段 1~8 位（日期戳）且无前导零；-rc、空格、脚本注入、尾随垃圾全部拒绝。
  static const QRegularExpression versionPattern(QStringLiteral(
      "\\A(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,7})\\z"));
  const auto match = versionPattern.match(newestVersion);
  if (!match.hasMatch()) {
    qWarning().noquote() << "version check: malformed version response, ignored";
    return;
  }

  // 每段再用 toInt(&ok) 校验；任何转换失败即无更新，不提示、不跳转、不发信号。
  for (int i = 1; i <= 4; ++i) {
    bool ok = false;
    match.captured(i).toInt(&ok);
    if (!ok) {
      qWarning().noquote() << "version check: invalid version segment, ignored";
      return;
    }
  }

  qDebug().noquote() << "version check response:" << newestVersion;

  if (compareVersions(kVersion, newestVersion) > 0) {
    qWarning().noquote() //
        << QStringLiteral("current version %1 out of date, update available: %2").arg(kVersion, newestVersion);
    Q_EMIT updateFound(newestVersion);
  } else {
    qDebug().noquote() << QStringLiteral("current version %1 is upto date").arg(kVersion);
  }
}

int VersionChecker::compareVersions(const QString &left, const QString &right)
{
  // 一期版本模型：major.minor.patch.tweak 四段纯数字，逐段按数值比较，禁止字典序。
  const QStringList leftParts = left.split(QLatin1Char('.'));
  const QStringList rightParts = right.split(QLatin1Char('.'));
  if (leftParts.size() != 4 || rightParts.size() != 4)
    return -1; // 格式异常一律视为「无更新」，fail-safe。

  int leftValues[4] = {0, 0, 0, 0};
  int rightValues[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; ++i) {
    bool leftOk = false;
    bool rightOk = false;
    leftValues[i] = leftParts.at(i).toInt(&leftOk);
    rightValues[i] = rightParts.at(i).toInt(&rightOk);
    if (!leftOk || !rightOk)
      return -1;
  }

  for (int i = 0; i < 4; ++i) {
    if (rightValues[i] > leftValues[i])
      return 1; // right 比 left 新，保持既有返回语义。
    if (rightValues[i] < leftValues[i])
      return -1;
  }
  return 0;
}
