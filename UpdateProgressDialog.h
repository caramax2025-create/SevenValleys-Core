/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 升级进度/失败展示（P2 §3.2 / AC-05-4 / AC-08-2 / AC-09-5 / AC-10-1）。
 * 文案精确匹配 AC；暗色星空风格；纯中文硬编码。
 * 失败态额外提供「退出程序」出口（真正的退出软件），与「取消」（放弃升级回到主界面）语义不同。
 */

#pragma once

#include <QDialog>

class QLabel;
class QProgressBar;
class QPushButton;

class UpdateProgressDialog : public QDialog
{
  Q_OBJECT
public:
  explicit UpdateProgressDialog(QWidget *parent = nullptr);

  /** 更新阶段文本与进度百分比。 */
  void setStage(const QString &text, int percent);

  /**
   * @brief 展示失败态。
   * @param message    面向用户的固定中文文案（AC 逐字）
   * @param retryable  是否显示「重试」按钮（下载失败时 true：AC-05-4 重试/取消）
   */
  void showFailure(const QString &message, bool retryable);

Q_SIGNALS:
  void retry();
  void cancelled();
  /** 失败态「退出程序」：请求 MainWindow 走既有退出清理流程，区别于 cancelled()。 */
  void quitRequested();

private:
  void closeEvent(class QCloseEvent *event) override;

  QLabel *m_label = nullptr;
  QProgressBar *m_bar = nullptr;
  QPushButton *m_btnRetry = nullptr;
  QPushButton *m_btnCancel = nullptr;
  QPushButton *m_btnQuit = nullptr; // 仅 showFailure() 失败态可见
};
