/*
 * SevenValleys - 七谷智能跨屏系统
 * V3.55 云端账号校验：WorkBuddy Cloud Service Auth REST 客户端
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "CloudAuthClient.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>

#include <QDebug>

namespace {
// 云端端点、公钥与本地凭证混淆密钥均由内部构建在编译期注入
// （gui 目标 target_compile_definitions）；公开源码默认不附带任何真实配置，
// 空值表示不启用云登录。
#ifndef SV_CLOUD_ENDPOINT
#define SV_CLOUD_ENDPOINT ""
#endif
#ifndef SV_CLOUD_PUBKEY
#define SV_CLOUD_PUBKEY ""
#endif
#ifndef SV_CREDENTIAL_XOR_KEY
#define SV_CREDENTIAL_XOR_KEY ""
#endif

const auto kBaseUrl = QStringLiteral(SV_CLOUD_ENDPOINT) + QStringLiteral("/.cloud/auth");
const auto kDbBaseUrl = QStringLiteral(SV_CLOUD_ENDPOINT) + QStringLiteral("/.cloud/database/rest");
const auto kAccessKey = QStringLiteral(SV_CLOUD_PUBKEY);
const auto kOrigin = QStringLiteral(SV_CLOUD_ENDPOINT);

const auto kSettingsOrg = QStringLiteral("SevenValleys");
const auto kSettingsApp = QStringLiteral("CloudAuth");
const auto kKeyRefresh = QStringLiteral("refreshToken");
const auto kKeyAccess = QStringLiteral("accessToken");
const auto kKeyEmail = QStringLiteral("email");
const auto kKeyExpires = QStringLiteral("expiresAt");
// "保存密码"：本地凭证键（与会话 token 分开管理，退出登录不清除）
const auto kKeySavedUser = QStringLiteral("savedUser");
const auto kKeySavedPass = QStringLiteral("savedPass");

QByteArray makeBody(const QJsonObject &obj)
{
  return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

// 可逆混淆：避免密码以明文落在注册表。注意这不是强加密，仅防止直接窥视；
// 真正的保护依赖 Windows 账户隔离（QSettings 位于当前用户 HKCU）。
QByteArray obfuscate(const QString &s)
{
  const QByteArray key = QByteArrayLiteral(SV_CREDENTIAL_XOR_KEY);
  if (key.isEmpty())
    return QByteArray();
  const auto raw = s.toUtf8();
  QByteArray out(raw.size(), Qt::Uninitialized);
  const int klen = key.size();
  for (int i = 0; i < raw.size(); ++i)
    out[i] = static_cast<char>(raw[i] ^ key[i % klen]);
  return out.toBase64();
}

QString deobfuscate(const QByteArray &b64)
{
  const QByteArray key = QByteArrayLiteral(SV_CREDENTIAL_XOR_KEY);
  if (key.isEmpty())
    return QString();
  const auto raw = QByteArray::fromBase64(b64);
  QByteArray out(raw.size(), Qt::Uninitialized);
  const int klen = key.size();
  for (int i = 0; i < raw.size(); ++i)
    out[i] = static_cast<char>(raw[i] ^ key[i % klen]);
  return QString::fromUtf8(out);
}
} // namespace

CloudAuthClient::CloudAuthClient(QObject *parent)
    : QObject(parent), m_manager(new QNetworkAccessManager(this))
{
}

CloudAuthClient::~CloudAuthClient() = default;

bool CloudAuthClient::hasSession() const
{
  QSettings s(kSettingsOrg, kSettingsApp);
  return !s.value(kKeyRefresh).toString().isEmpty();
}

void CloudAuthClient::signOut()
{
  QSettings s(kSettingsOrg, kSettingsApp);
  s.remove(kKeyRefresh);
  s.remove(kKeyAccess);
  s.remove(kKeyEmail);
  s.remove(kKeyExpires);
  s.sync();
}

void CloudAuthClient::saveCredentials(const QString &email, const QString &password)
{
  QSettings s(kSettingsOrg, kSettingsApp);
  s.setValue(kKeySavedUser, obfuscate(email));
  s.setValue(kKeySavedPass, obfuscate(password));
  s.sync();
}

bool CloudAuthClient::savedCredentials(QString &outEmail, QString &outPassword) const
{
  QSettings s(kSettingsOrg, kSettingsApp);
  const auto u = s.value(kKeySavedUser).toByteArray();
  const auto p = s.value(kKeySavedPass).toByteArray();
  if (u.isEmpty() || p.isEmpty())
    return false;
  outEmail = deobfuscate(u);
  outPassword = deobfuscate(p);
  return !outEmail.isEmpty() && !outPassword.isEmpty();
}

void CloudAuthClient::clearSavedCredentials()
{
  QSettings s(kSettingsOrg, kSettingsApp);
  s.remove(kKeySavedUser);
  s.remove(kKeySavedPass);
  s.sync();
}

QString CloudAuthClient::accessToken() const
{
  QSettings s(kSettingsOrg, kSettingsApp);
  return s.value(kKeyAccess).toString();
}

void CloudAuthClient::reportUsage(int seconds)
{
  const auto token = accessToken();
  if (token.isEmpty()) {
    Q_EMIT usageReported(0, false, false, QStringLiteral("未登录，无法上报用量"));
    return;
  }
  const QString url = kDbBaseUrl + QStringLiteral("/rpc/report_usage");
  postFull(url, makeBody({{QStringLiteral("p_seconds"), seconds}}), token, QString(), false, seconds);
}

void CloudAuthClient::fetchAccountState()
{
  const auto token = accessToken();
  if (token.isEmpty()) {
    AccountState s;
    s.message = QStringLiteral("未登录，无法查询账号等级");
    Q_EMIT accountStateReady(s);
    return;
  }
  const QUrl requestUrl(kDbBaseUrl + QStringLiteral("/rpc/get_account_state"));
  QNetworkRequest req(requestUrl);
  req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  req.setRawHeader("x-wb-webapp-access-key", kAccessKey.toUtf8());
  req.setRawHeader("Origin", kOrigin.toUtf8());
  req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
  QNetworkReply *reply = m_manager->post(req, makeBody(QJsonObject()));
  connect(reply, &QNetworkReply::finished, this,
          [this, reply]() { onAccountStateReply(reply); });
}

void CloudAuthClient::onAccountStateReply(QNetworkReply *reply)
{
  reply->deleteLater();
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  const QByteArray payload = reply->readAll();
  AccountState s;
  if (status < 200 || status >= 300) {
    s.message = errorText(payload, status);
    qWarning() << "account state query failed:" << qPrintable(s.message);
    Q_EMIT accountStateReady(s);
    return;
  }
  // RPC 返回 [{"account_email":..,"account_level":..,"expires_at":..,
  //           "daily_limit_seconds":..,"today_seconds":..}]
  const auto arr = QJsonDocument::fromJson(payload).array();
  if (arr.isEmpty() || !arr.first().isObject()) {
    s.message = QStringLiteral("服务端未返回账号状态");
    Q_EMIT accountStateReady(s);
    return;
  }
  const auto obj = arr.first().toObject();
  s.level = obj.value(QStringLiteral("account_level")).toString();
  s.dailyLimitSeconds = obj.value(QStringLiteral("daily_limit_seconds")).toInt();
  s.todaySeconds = obj.value(QStringLiteral("today_seconds")).toInt();
  if (s.level.isEmpty())
    s.level = QStringLiteral("trial");
  s.ok = true;
  Q_EMIT accountStateReady(s);
}

void CloudAuthClient::refreshAndRetryUsage(int seconds)
{
  QSettings s(kSettingsOrg, kSettingsApp);
  const auto refresh = s.value(kKeyRefresh).toString();
  if (refresh.isEmpty()) {
    Q_EMIT usageReported(0, false, false, QStringLiteral("会话已过期，请重新登录"));
    return;
  }
  // 复用 token 端点续期；完成后用新 token 重发用量（仅重试一次）
  QNetworkReply *reply = post(QStringLiteral("/v1/token"),
      makeBody({{QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
                {QStringLiteral("refresh_token"), refresh}}));
  // post() 内部已把 /v1/token 路由到 onAuthReply；这里额外挂一个 lambda 触发重发
  connect(reply, &QNetworkReply::finished, this, [this, seconds]() {
    const auto newToken = accessToken();
    if (newToken.isEmpty()) {
      Q_EMIT usageReported(0, false, false, QStringLiteral("会话续期失败，请重新登录"));
      return;
    }
    const QString url = kDbBaseUrl + QStringLiteral("/rpc/report_usage");
    postFull(url, makeBody({{QStringLiteral("p_seconds"), seconds}}), newToken, QString(), true, seconds);
  });
}

void CloudAuthClient::restoreSession()
{
  QSettings s(kSettingsOrg, kSettingsApp);
  const auto refresh = s.value(kKeyRefresh).toString();
  if (refresh.isEmpty()) {
    AuthResult r;
    r.message = QStringLiteral("no local session");
    Q_EMIT authFinished(r);
    return;
  }
  post(QStringLiteral("/v1/token"),
       makeBody({{QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
                 {QStringLiteral("refresh_token"), refresh}}));
}

void CloudAuthClient::sendCode(const QString &email)
{
  m_pendingEmail = email;
  post(QStringLiteral("/v1/verification"),
       makeBody({{QStringLiteral("email"), email},
                 {QStringLiteral("usage"), QStringLiteral("email")}}));
}

void CloudAuthClient::signInWithPassword(const QString &email, const QString &password)
{
  m_pendingEmail = email;
  m_pendingPassword.clear();
  post(QStringLiteral("/v1/signin"),
       makeBody({{QStringLiteral("username"), email},
                 {QStringLiteral("password"), password}}));
}

void CloudAuthClient::verifyAndSignIn(const QString &email, const QString &verificationId,
                                      bool isExistingUser, const QString &code,
                                      const QString &password)
{
  m_pendingEmail = email;
  m_pendingPassword = password;
  m_pendingExistingUser = isExistingUser;
  post(QStringLiteral("/v1/verification/verify"),
       makeBody({{QStringLiteral("verification_id"), verificationId},
                 {QStringLiteral("verification_code"), code}}));
}

QNetworkReply *CloudAuthClient::post(const QString &path, const QByteArray &body)
{
  QNetworkRequest req(QUrl(kBaseUrl + path));
  req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  req.setRawHeader("x-wb-webapp-access-key", kAccessKey.toUtf8());
  req.setRawHeader("Origin", kOrigin.toUtf8());
  QNetworkReply *reply = m_manager->post(req, body);

  // 发码端点与换 session 端点走不同的解析槽
  if (path == QStringLiteral("/v1/verification")) {
    connect(reply, &QNetworkReply::finished, this,
            [this, reply]() { onSendCodeReply(reply); });
  } else {
    connect(reply, &QNetworkReply::finished, this,
            [this, reply]() { onAuthReply(reply); });
  }
  return reply;
}

QNetworkReply *CloudAuthClient::postFull(const QString &url, const QByteArray &body,
                                         const QString &token, const QString &prefer, bool retried,
                                         int seconds)
{
  const QUrl requestUrl(url);
  QNetworkRequest req(requestUrl);
  req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  req.setRawHeader("x-wb-webapp-access-key", kAccessKey.toUtf8());
  req.setRawHeader("Origin", kOrigin.toUtf8());
  if (!token.isEmpty())
    req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
  if (!prefer.isEmpty())
    req.setRawHeader("Prefer", prefer.toUtf8());
  QNetworkReply *reply = m_manager->post(req, body);
  connect(reply, &QNetworkReply::finished, this,
          [this, reply, retried, seconds]() { onUsageReply(reply, seconds, retried); });
  return reply;
}

void CloudAuthClient::onUsageReply(QNetworkReply *reply, int seconds, bool retried)
{
  reply->deleteLater();
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  const QByteArray payload = reply->readAll();

  // 401：会话过期，续期后重试一次
  if (status == 401 && !retried) {
    refreshAndRetryUsage(seconds);
    return;
  }
  if (status < 200 || status >= 300) {
    Q_EMIT usageReported(0, false, false, errorText(payload, status));
    return;
  }
  // RPC 返回 [{"total_seconds":N,"allowed":bool}]
  const auto arr = QJsonDocument::fromJson(payload).array();
  if (arr.isEmpty()) {
    Q_EMIT usageReported(0, false, false, QStringLiteral("服务端未返回用量结果"));
    return;
  }
  const auto obj = arr.first().toObject();
  const int total = obj.value(QStringLiteral("total_seconds")).toInt();
  const bool allowed = obj.value(QStringLiteral("allowed")).toBool();
  Q_EMIT usageReported(total, allowed, true, QString());
}

QString CloudAuthClient::errorText(const QByteArray &payload, int httpStatus)
{
  const auto doc = QJsonDocument::fromJson(payload);
  const auto obj = doc.object();
  QString msg = obj.value(QStringLiteral("error_description")).toString();
  if (msg.isEmpty())
    msg = obj.value(QStringLiteral("message")).toString();
  if (msg.isEmpty())
    msg = obj.value(QStringLiteral("error")).toString();
  if (msg.isEmpty())
    msg = QString::fromUtf8(payload).left(120);
  if (msg.isEmpty())
    msg = QStringLiteral("HTTP %1").arg(httpStatus);
  return msg;
}

void CloudAuthClient::onSendCodeReply(QNetworkReply *reply)
{
  reply->deleteLater();
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  const QByteArray payload = reply->readAll();
  SendCodeResult r;
  if (status < 200 || status >= 300) {
    r.message = errorText(payload, status);
    Q_EMIT sendCodeFinished(r);
    return;
  }
  const auto obj = QJsonDocument::fromJson(payload).object();
  r.verificationId = obj.value(QStringLiteral("verification_id")).toString();
  r.isExistingUser = obj.value(QStringLiteral("is_user")).toBool();
  r.ok = !r.verificationId.isEmpty();
  if (!r.ok)
    r.message = QStringLiteral("服务端未返回 verification_id");
  Q_EMIT sendCodeFinished(r);
}

void CloudAuthClient::onAuthReply(QNetworkReply *reply)
{
  reply->deleteLater();
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  const QByteArray payload = reply->readAll();
  AuthResult r;

  // /v1/verification/verify 返回的是一次性 verification_token，不是 session
  if (reply->url().path().endsWith(QStringLiteral("/v1/verification/verify"))) {
    if (status < 200 || status >= 300) {
      r.message = errorText(payload, status);
      Q_EMIT authFinished(r);
      return;
    }
    const auto vt = QJsonDocument::fromJson(payload).object()
                        .value(QStringLiteral("verification_token")).toString();
    if (vt.isEmpty()) {
      r.message = QStringLiteral("服务端未返回 verification_token");
      Q_EMIT authFinished(r);
      return;
    }
    if (m_pendingExistingUser) {
      // 已有账号：用 verification_token 直接 signin（无需密码）
      post(QStringLiteral("/v1/signin"),
           makeBody({{QStringLiteral("username"), m_pendingEmail},
                     {QStringLiteral("verification_token"), vt}}));
    } else {
      // 新账号：signup 必须带密码
      if (m_pendingPassword.isEmpty()) {
        r.message = QStringLiteral("注册需要密码");
        Q_EMIT authFinished(r);
        return;
      }
      post(QStringLiteral("/v1/signup"),
           makeBody({{QStringLiteral("email"), m_pendingEmail},
                     {QStringLiteral("password"), m_pendingPassword},
                     {QStringLiteral("verification_token"), vt}}));
    }
    return;
  }

  // 其余端点（signin / signup / token）直接返回 session
  if (status < 200 || status >= 300) {
    r.message = errorText(payload, status);
    Q_EMIT authFinished(r);
    return;
  }
  const auto obj = QJsonDocument::fromJson(payload).object();
  r.accessToken = obj.value(QStringLiteral("access_token")).toString();
  r.refreshToken = obj.value(QStringLiteral("refresh_token")).toString();
  r.userId = obj.value(QStringLiteral("sub")).toString();
  const auto meta = obj.value(QStringLiteral("user_metadata")).toObject();
  r.email = obj.value(QStringLiteral("email")).toString();
  if (r.email.isEmpty())
    r.email = meta.value(QStringLiteral("email")).toString();
  if (r.email.isEmpty())
    r.email = m_pendingEmail;
  r.ok = !r.accessToken.isEmpty();
  if (!r.ok) {
    r.message = QStringLiteral("服务端未返回 access_token");
    Q_EMIT authFinished(r);
    return;
  }

  // 持久化 refresh token：下次启动尝试静默续期
  QSettings s(kSettingsOrg, kSettingsApp);
  if (!r.refreshToken.isEmpty())
    s.setValue(kKeyRefresh, r.refreshToken);
  s.setValue(kKeyAccess, r.accessToken);
  s.setValue(kKeyEmail, r.email);
  s.setValue(kKeyExpires, obj.value(QStringLiteral("expires_in")).toInt());
  s.sync();

  Q_EMIT authFinished(r);
}
