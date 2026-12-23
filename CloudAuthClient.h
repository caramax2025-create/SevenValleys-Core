/*
 * SevenValleys - 七谷智能跨屏系统
 * V3.55 云端账号校验：WorkBuddy Cloud Service Auth REST 客户端
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

/**
 * @brief 直连 WorkBuddy Cloud Service 的 Auth REST 客户端。
 *
 * 请求格式与官方 SDK 一致：
 *   BaseURL   = endpoint + "/.cloud/auth"
 *   Header    = x-wb-webapp-access-key: <publishableKey>
 *               Origin: <endpoint>
 *               Content-Type: application/json
 *
 * 所有方法异步，通过信号返回结果，不阻塞 UI 线程。
 */
class CloudAuthClient : public QObject
{
  Q_OBJECT
public:
  struct SendCodeResult {
    bool ok = false;
    QString verificationId;
    bool isExistingUser = false;
    QString message;
  };
  struct AuthResult {
    bool ok = false;
    QString accessToken;
    QString refreshToken;
    QString userId;
    QString email;
    QString message;
  };
  /// 账号等级与额度状态（供标题栏显示等级/剩余时间）
  struct AccountState {
    bool ok = false;
    QString level;              // admin / vip / trial
    int dailyLimitSeconds = 3600; // 0 表示无限制
    int todaySeconds = 0;       // 今日已用秒数
    QString message;
  };

  explicit CloudAuthClient(QObject *parent = nullptr);
  ~CloudAuthClient() override;

  /// 本地是否已有 refreshing token（用于启动时决定是否弹登录框）
  bool hasSession() const;
  /// 用本地 refresh token 静默续期；完成时发 authFinished
  void restoreSession();
  /// 清除本地会话（含会话 token，不动"保存的密码"）
  void signOut();

  /// 保存/读取登录凭证（"保存密码"功能，本地混淆存储）
  void saveCredentials(const QString &email, const QString &password);
  bool savedCredentials(QString &outEmail, QString &outPassword) const;
  void clearSavedCredentials();

  void sendCode(const QString &email);
  /// 验码并登录（isExistingUser 来自发码结果）
  void verifyAndSignIn(const QString &email, const QString &verificationId,
                       bool isExistingUser, const QString &code,
                       const QString &password = QString());
  /// 邮箱+密码登录
  void signInWithPassword(const QString &email, const QString &password);

  /// 上报用量（秒），服务端 RPC 累计并判断是否超额；401 时自动续期后重试
  void reportUsage(int seconds);
  /// 查询账号等级与今日额度（只读 RPC get_account_state）
  void fetchAccountState();
  /// 当前 access token（供用量/数据库请求使用）
  QString accessToken() const;

Q_SIGNALS:
  void sendCodeFinished(const SendCodeResult &result);
  void authFinished(const AuthResult &result);
  /// 用量上报结果：totalSeconds 今日累计秒数，allowed 是否仍可使用
  void usageReported(int totalSeconds, bool allowed, bool ok, const QString &message);
  /// 账号等级查询结果
  void accountStateReady(const AccountState &state);

private:
  void onSendCodeReply(QNetworkReply *reply);
  void onAuthReply(QNetworkReply *reply);
  void onUsageReply(QNetworkReply *reply, int seconds, bool retried);
  void refreshAndRetryUsage(int seconds);
  void onAccountStateReply(QNetworkReply *reply);
  QNetworkReply *post(const QString &path, const QByteArray &body);
  QNetworkReply *postFull(const QString &url, const QByteArray &body, const QString &token,
                          const QString &prefer, bool retried, int seconds);
  static QString errorText(const QByteArray &payload, int httpStatus);

  QNetworkAccessManager *m_manager = nullptr;
  QString m_pendingEmail;
  bool m_pendingExistingUser = false;
  QString m_pendingPassword;
  int m_restoreAttempts = 0;
};
