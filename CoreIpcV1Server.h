/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QStringList>

class QLocalServer;
class QLocalSocket;

namespace deskflow::core::ipc {

//! IPC v1 默认管道名（kCoreIpcV1Name）。
QString ipcV1ServerName();

//! IPC v1 token 文件默认路径（可用环境变量 SEVENVALLEYS_IPC_V1_TOKEN_FILE 覆盖）。
QString ipcV1TokenPath();

/**
 * IPC v1 服务端：闭源客户端/控制台接入开源内核的公开契约。
 *
 * 传输为独立于 legacy 协议的本地管道（JSON-Lines），首次连接必须使用 token 完成 hello 鉴权。
 * 协议细节见 docs/IPC-v1-协议与许可边界.md。
 */
class CoreIpcV1Server : public QObject
{
  Q_OBJECT

public:
  struct Config
  {
    //! 空则使用 ipcV1ServerName() / ipcV1TokenPath()；测试可覆盖。
    QString serverName;
    QString tokenFile;
    //! "server" 或 "client"。
    QString mode;
    int maxClients = 16;
    int authTimeoutMs = 10000;
    //! 是否把内核日志输出器接入 log.subscribe（生产开启；单测可关）。
    bool captureLogs = true;
  };

  static constexpr int kProtocolVersion = 1;
  static constexpr int kMaxMessageBytes = 256 * 1024;

  explicit CoreIpcV1Server(const Config &config, QObject *parent = nullptr);
  ~CoreIpcV1Server() override;

  //! 生成/写入 token 并开始监听；失败返回 false（不影响 legacy 协议）。
  bool start();
  bool isListening() const;
  QString token() const { return m_token; }
  QString serverName() const { return m_config.serverName; }
  QString tokenFile() const { return m_config.tokenFile; }

public Q_SLOTS:
  //! 接收 legacy IpcServer 的广播；缓存状态并转发为 v1 事件。
  void observeLegacyMessage(const QString &command, const QString &args);
  //! 日志输出器转发入口（主线程调用）。
  void onLogMessage(int level, const QString &message);

Q_SIGNALS:
  void stopProcessRequested();

private:
  struct ClientState
  {
    QByteArray buffer;
    bool authenticated = false;
    bool eventsSubscribed = false;
    //! -1 表示未订阅；否则为允许推送的最大日志级别（LogLevel::Level 数值）。
    int logLevel = -1;
  };

  void handleNewConnection();
  void handleReadyRead();
  void handleDisconnected();
  void handleErrorOccurred();

  void processLine(QLocalSocket *socket, const QByteArray &line);
  void handleHello(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &params);
  void handleLogSubscribe(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &params);
  void handleCoreStop(QLocalSocket *socket, const QJsonValue &id);

  void sendJson(QLocalSocket *socket, const QJsonObject &object) const;
  void sendOk(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &data = {}) const;
  void sendError(QLocalSocket *socket, const QJsonValue &id, const QString &code, const QString &message) const;
  void closeWithError(QLocalSocket *socket, const QJsonValue &id, const QString &code, const QString &message);
  void removeClient(QLocalSocket *socket);
  void broadcastEvent(const QString &event, const QString &data);
  QJsonObject versionObject() const;
  QJsonObject stateSnapshot() const;

  Config m_config;
  QLocalServer *m_server = nullptr;
  QHash<QLocalSocket *, ClientState> m_clients;
  QString m_token;
  QDateTime m_startedAtUtc;
  quint64 m_logGeneration = 0;

  bool m_hasConnectionState = false;
  QString m_connectionState;
  QStringList m_connectedClients;
  QString m_securityLevel;
  bool m_stopping = false;
};

} // namespace deskflow::core::ipc
