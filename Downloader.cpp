/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Downloader.h"

#include "common/UrlConstants.h"
#include "common/VersionInfo.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace {
// 程序包大小上限 200MB，连接超时 15s，整体超时 300s（R-08 / R-09 / AC-05-3/4）。
constexpr qint64 kMaxPackageBytes = 200LL * 1024 * 1024;
constexpr int kConnectTimeoutMs = 15000;
constexpr int kTotalTimeoutMs = 300000;

// 四点加固：最多 3 次尝试（含首次），失败退避 1s → 3s 严格递增（AC-03）。
constexpr int kMaxAttempts = 3;
constexpr int kRetryDelay1Ms = 1000;
constexpr int kRetryDelay2Ms = 3000;
} // namespace

QNetworkRequest makeUpdateRequest(const QUrl &url)
{
  QNetworkRequest request(url);
  // 禁止跨站重定向：同源策略仅允许同 scheme/host/port 跳转。
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
  // 连接/传输阶段无响应超时 15s（Qt6 用 setTransferTimeout 表达空闲超时）。
  request.setTransferTimeout(kConnectTimeoutMs);
  // 请求头白名单三件套：不携带任何设备/用户/路径/认证信息。
  const auto userAgent = QStringLiteral("SevenValleys/%1 (Windows)").arg(QString::fromUtf8(kVersion));
  request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
  request.setRawHeader("X-Deskflow-Version", QByteArray(kVersion));
  // 只发语言大类（如 zh / en），不发 zh_CN 这类完整 locale 组合。
  const auto language = QLocale::system().name().section('_', 0, 0).section('-', 0, 0).toUtf8();
  request.setRawHeader("X-Deskflow-Language", language);
#ifdef SV_UPDATE_TEST
  // 测试基线版专用：私有分享站的匿名鉴权 cookie；正式版不带。
  request.setRawHeader("Cookie", kUpdateSiteCookie.toUtf8());
#endif
  return request;
}

QString Downloader::timestamp()
{
  // Qt::ISODateWithMs 形如 2026-12-15T16:23:01.123，QA 可据此逐次复算退避间隔。
  return QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
}

Downloader::Downloader(QObject *parent)
    : QObject(parent),
      m_network(new QNetworkAccessManager(this)),
      m_timeout(new QTimer(this)),
      m_retryTimer(new QTimer(this))
{
  m_timeout->setSingleShot(true);
  m_timeout->setInterval(kTotalTimeoutMs);
  connect(m_timeout, &QTimer::timeout, this, &Downloader::onTimeout);

  m_retryTimer->setSingleShot(true);
  connect(m_retryTimer, &QTimer::timeout, this, &Downloader::onRetryTimer);
}

Downloader::~Downloader()
{
  cancel();
}

void Downloader::start(const QUrl &url, const QString &tempDir)
{
  cancel(); // 递增 generation，使上一次流程的在途回调/定时器彻底失效。
  m_origin = url;
  m_retryUrl = url;
  m_tempDir = tempDir;
  m_retryTempDir = tempDir;
  m_finalName = QFileInfo(url.path()).fileName();
  if (m_finalName.isEmpty())
    m_finalName = QStringLiteral("package.zip");
  if (!m_finalName.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
    m_finalName += QStringLiteral(".zip");

  QDir().mkpath(m_tempDir);
  // 若上次残留半包/成品，先清理，避免污染本次下载。
  removePart();
  if (QFile::exists(finalPath()))
    QFile::remove(finalPath());

  m_attempt = 1;
  startAttempt();
}

void Downloader::startAttempt()
{
  if (m_retryUrl.isEmpty() || m_retryTempDir.isEmpty())
    return;

  removePart(); // 重试前删 .part，避免残包追加污染（§5.4）。
  qInfo().noquote() << QStringLiteral("[download] %1 attempt=%2/%3 result=start url=%4")
                           .arg(timestamp())
                           .arg(m_attempt)
                           .arg(kMaxAttempts)
                           .arg(m_retryUrl.toString(QUrl::FullyDecoded));

  QNetworkRequest request = makeUpdateRequest(m_retryUrl);
  m_reply = m_network->get(request);
  m_reply->setReadBufferSize(kMaxPackageBytes);

  // 每个回调捕获 generation：cancel() 后即使信号已经入队也不会触发新请求或重复失败。
  const quint64 gen = m_generation;
  connect(m_reply, &QNetworkReply::readyRead, this, [this, gen]() {
    if (gen == m_generation)
      onReadyRead();
  });
  connect(m_reply, &QNetworkReply::finished, this, [this, gen]() {
    if (gen == m_generation)
      onFinished();
  });
  connect(m_reply, &QNetworkReply::redirected, this, [this, gen](const QUrl &url) {
    if (gen == m_generation)
      onRedirected(url);
  });

  m_timeout->start();
  m_active = true;
}

void Downloader::cancel()
{
  // generation 递增即让在途重试定时器与所有已排队的 reply 回调失效。
  ++m_generation;
  m_retryTimer->stop();
  if (m_reply) {
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
    m_reply = nullptr;
  }
  m_timeout->stop();
  if (m_active)
    removePart();
  m_active = false;
}

void Downloader::onRetryTimer()
{
  // 取消/新 start() 都会递增 generation；此处不匹配则直接丢弃，保证取消后零新请求。
  if (!m_active || m_retryGeneration != m_generation)
    return;
  m_retryTimer->stop();
  startAttempt();
}

void Downloader::onRedirected(const QUrl &url)
{
  // 显式同源比对：跨站 302 一律中止、不落盘、不重试（不可重试错误）。
  if (!url.isEmpty() && url.host() != m_origin.host())
    abortWithFailure(QStringLiteral("redirect refused: cross-origin"), false);
}

void Downloader::onReadyRead()
{
  if (!m_reply || !m_active)
    return;

  // Content-Length 预检：声明 >200MB 立即中止且不创建目标文件（AC-05-3）。
  const QVariant lenVar = m_reply->header(QNetworkRequest::ContentLengthHeader);
  if (lenVar.isValid()) {
    const qint64 declared = lenVar.toLongLong();
    if (declared > kMaxPackageBytes) {
      const qint64 mb = declared / (1024 * 1024) + (declared % (1024 * 1024) ? 1 : 0);
      abortWithFailure(QStringLiteral("package too large: %1MB > 200MB").arg(mb), false);
      return;
    }
  }

  QFile file(partPath());
  if (!file.open(QIODevice::Append)) {
    abortWithFailure(QStringLiteral("cannot write part file"), false);
    return;
  }
  const QByteArray chunk = m_reply->readAll();
  file.write(chunk);
  file.close();

  // 实际写入超过上限也要中止（服务器谎报 Content-Length 的兜底）。
  if (QFileInfo(partPath()).size() > kMaxPackageBytes)
    abortWithFailure(QStringLiteral("package too large"), false);
}

void Downloader::onFinished()
{
  if (!m_reply || !m_active)
    return;
  QNetworkReply *reply = m_reply;
  m_reply = nullptr;
  m_timeout->stop();

  const bool ok = (reply->error() == QNetworkReply::NoError);
  const QString reason = reply->errorString();
  reply->deleteLater();
  if (!ok) {
    // 网络错误 / 超时 / HTTP 5xx 等由 Qt 统一落到 error()，均按可重试处理（§5.4）。
    handleAttemptFailure(reason.isEmpty() ? QStringLiteral("network error") : reason, true);
    return;
  }

  // 完成：.part -> 目标文件（原子 rename）。rename 失败属不可重试错误。
  if (QFile::exists(finalPath()))
    QFile::remove(finalPath());
  if (!QFile::rename(partPath(), finalPath())) {
    handleAttemptFailure(QStringLiteral("rename failed"), false);
    return;
  }

  qInfo().noquote() << QStringLiteral("[download] %1 attempt=%2/%3 result=success path=%4")
                           .arg(timestamp())
                           .arg(m_attempt)
                           .arg(kMaxAttempts)
                           .arg(finalPath());
  m_active = false;
  Q_EMIT finished(finalPath());
}

void Downloader::onTimeout()
{
  if (m_active)
    abortWithFailure(QStringLiteral("download timeout"), true);
}

void Downloader::abortWithFailure(const QString &reason, bool retryable)
{
  if (m_reply) {
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
    m_reply = nullptr;
  }
  m_timeout->stop();
  removePart();
  handleAttemptFailure(reason, retryable);
}

void Downloader::handleAttemptFailure(const QString &reason, bool retryable)
{
  qWarning().noquote() << QStringLiteral("[download] %1 attempt=%2/%3 result=failed reason=%4 retryable=%5")
                              .arg(timestamp())
                              .arg(m_attempt)
                              .arg(kMaxAttempts)
                              .arg(reason)
                              .arg(retryable ? QStringLiteral("yes") : QStringLiteral("no"));
  Q_EMIT attemptFailed(m_attempt, reason);

  const bool willRetry = retryable && m_attempt < kMaxAttempts;
  if (!willRetry) {
    // 第 3 次失败（或不可重试错误）：终态失败，只 emit 一次 failed。
    m_retryTimer->stop();
    m_active = false;
    Q_EMIT failed(reason);
    return;
  }

  // 第 1、2 次可重试失败：删半包 + 递增退避（1s → 3s），复用同一 URL / 临时目录。
  removePart();
  const int delay = (m_attempt == 1) ? kRetryDelay1Ms : kRetryDelay2Ms;
  m_retryGeneration = m_generation;
  m_retryTimer->setInterval(delay);
  m_retryTimer->start();
  ++m_attempt;
  qInfo().noquote() << QStringLiteral("[download] %1 retry scheduled in %2ms nextAttempt=%3")
                           .arg(timestamp())
                           .arg(delay)
                           .arg(m_attempt);
}

QString Downloader::partPath() const
{
  return m_tempDir + QLatin1Char('/') + m_finalName + QStringLiteral(".part");
}

QString Downloader::finalPath() const
{
  return m_tempDir + QLatin1Char('/') + m_finalName;
}

void Downloader::removePart()
{
  const QString p = partPath();
  if (!p.isEmpty() && QFile::exists(p))
    QFile::remove(p);
}
