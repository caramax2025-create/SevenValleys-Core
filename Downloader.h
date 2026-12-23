/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * 二期升级引擎：HTTPS 程序包下载（P2 §3.2 / §6.1 / §6.2 / AC-05）。
 * 四点加固：失败自动重试 2 次（1s / 3s 递增退避），取消立即中断（AC-03/04/05）。
 */

#pragma once

#include <QObject>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

/**
 * @brief 生成只含白名单三件套的请求（§6.1）。
 * 禁止 Authorization/Bearer/deviceId/username/配置路径/完整 locale。
 * UA / X-Deskflow-Version / X-Deskflow-Language（仅语言大类）。
 */
class Downloader;

class Downloader : public QObject
{
  Q_OBJECT
public:
  explicit Downloader(QObject *parent = nullptr);
  ~Downloader() override;

  /**
   * @brief 下载 packageUrl 到系统临时目录 SevenValleys-update-<pid>/<name>（先 .part 后 rename）。
   * @param url       已经过 Manifest 严格校验的 https URL
   * @param tempDir   目标临时目录（调用方创建）
   */
  void start(const QUrl &url, const QString &tempDir);

  /** 取消下载并删除半包；在途重试定时器一并失效（AC-05-4 / AC-05 加固-取消）。 */
  void cancel();

Q_SIGNALS:
  void finished(const QString &filePath);
  void failed(const QString &reason);
  /** 每次尝试的失败观测信号（可选，供日志/QA 复算退避间隔）。 */
  void attemptFailed(int attempt, const QString &reason);

private Q_SLOTS:
  void onReadyRead();
  void onFinished();
  void onRedirected(const QUrl &url);
  void onTimeout();
  void onRetryTimer();

private:
  /** 单次失败出口：统一决定「重试 or 终态失败」，并打结果日志。 */
  void handleAttemptFailure(const QString &reason, bool retryable);
  /** 启动第 m_attempt 次尝试（含首次），打起点日志。 */
  void startAttempt();
  void abortWithFailure(const QString &reason, bool retryable);
  void removePart();
  QString partPath() const;
  QString finalPath() const;
  /** ISO8601（毫秒）时间戳，供 QA 复算 t2-t1 < t3-t2。 */
  static QString timestamp();

  QNetworkAccessManager *m_network = nullptr;
  QNetworkReply *m_reply = nullptr;
  QTimer *m_timeout = nullptr;
  QTimer *m_retryTimer = nullptr;

  // 原始请求缓存：重试复用同一 URL 与临时目录（R-09）。
  QUrl m_origin;      // 原始 URL，用于同源比对
  QUrl m_retryUrl;    // 原始 URL，重试 GET 使用
  QString m_tempDir;  // 目标临时目录
  QString m_retryTempDir;
  QString m_finalName;

  int m_attempt = 0;              // 当前尝试序号，1..kMaxAttempts
  bool m_active = false;          // 整个下载流程（含退避窗口）是否有效
  quint64 m_generation = 0;       // 每次 start/cancel 递增，使在途回调与定时器失效
  quint64 m_retryGeneration = 0;  // 排定退避时的 generation，用于取消校验
};

/** 白名单请求构造工具（供 Downloader 使用，集中实现避免漂移）。 */
class QNetworkRequest;
QNetworkRequest makeUpdateRequest(const QUrl &url);
