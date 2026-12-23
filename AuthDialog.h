/*
 * SevenValleys - 七谷智能跨屏系统
 * V3.55 账号体系：登录 / 注册对话框（接云端校验，深色星空风格）
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QDialog>
#include <QPoint>

#include "CloudAuthClient.h"

class QMouseEvent;
class QLineEdit;
class QPushButton;
class QLabel;
class QStackedWidget;
class QCheckBox;
class QTimer;

/**
 * @brief 账号登录 / 注册对话框，走 WorkBuddy 云端校验。
 *
 * exec() 返回 QDialog::Accepted 表示云端校验通过。
 */
class AuthDialog : public QDialog
{
  Q_OBJECT
public:
  explicit AuthDialog(QWidget *parent = nullptr);
  ~AuthDialog() override;

  /// 已验证的账号（邮箱），仅当 exec() == Accepted 时有效
  const QString &account() const { return m_account; }

protected:
  void paintEvent(QPaintEvent *event) override;
  // 无边框窗口：自绘标题栏的拖动
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;

private Q_SLOTS:
  void onLoginClicked();
  void onRegisterClicked();
  void switchToLogin();
  void switchToRegister();
  void onTermChanged(int state);
  void onSendCodeClicked();
  void onSendCodeFinished(const CloudAuthClient::SendCodeResult &result);
  void onAuthFinished(const CloudAuthClient::AuthResult &result);
  void onAutoLoginTick();        // 自动登录倒计时每秒回调
  void cancelAutoLogin();        // 用户点「取消」：停止本次自动登录

private:
  void buildUi();
  bool validateLogin(QString &outEmail, QString &outPwd);
  bool validateRegister(QString &outEmail, QString &outPwd, QString &outConfirm);
  void showHint(const QString &text, bool ok);
  void setBusy(bool busy);
  void startAutoLoginCountdown(); // 有保存凭证时启动 6 秒自动登录
  void stopAutoLoginCountdown();  // 停止倒计时并复原按钮文案

private:
  QStackedWidget *m_stack = nullptr;
  QWidget *m_loginPage = nullptr;
  QWidget *m_registerPage = nullptr;

  QLineEdit *m_loginEmail = nullptr;
  QLineEdit *m_loginPwd = nullptr;
  QCheckBox *m_savePwd = nullptr;
  QPushButton *m_toLogin = nullptr;
  QPushButton *m_toRegister = nullptr;
  QLineEdit *m_regEmail = nullptr;
  QLineEdit *m_regPwd = nullptr;
  QLineEdit *m_regConfirm = nullptr;
  QLineEdit *m_regCode = nullptr;

  QPushButton *m_loginBtn = nullptr;
  QPushButton *m_regBtn = nullptr;
  QPushButton *m_sendCodeBtn = nullptr;
  QLabel *m_hint = nullptr;
  QPushButton *m_cancelAutoBtn = nullptr;  // 自动登录倒计时中的「取消」按钮
  QTimer *m_autoLoginTimer = nullptr;      // 自动登录倒计时
  int m_autoLoginLeft = 0;                 // 剩余秒数
  bool m_autoLoginFired = false;           // 本次是否已触发自动登录，防重复提交

  QWidget *m_titleBar = nullptr;   // 自绘标题栏（拖动热区）
  QPoint m_dragStart;               // 拖动起点（窗口坐标）
  bool m_dragging = false;

  CloudAuthClient *m_client = nullptr;
  QString m_account;
  QString m_verificationId;
  bool m_isExistingUser = false;
  bool m_busy = false;
};
