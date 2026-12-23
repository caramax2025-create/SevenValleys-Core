/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "CoreIpcV1Server.h"

#include "base/ILogOutputter.h"
#include "base/Log.h"
#include "common/Constants.h"
#include "common/VersionInfo.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <atomic>

namespace deskflow::core::ipc {

namespace {

constexpr int kMaxLogMessageChars = 8192;

QMutex g_logTargetMutex;
CoreIpcV1Server *g_logTarget = nullptr;
quint64 g_logTargetGeneration = 0;
std::atomic<int> g_logSubscriberCount{0};
bool g_logOutputterInstalled = false;

//! 内核日志输出器：只把日志转发给 IPC v1 的日志订阅连接，不阻塞原日志链。
class CoreIpcV1LogOutputter : public ILogOutputter
{
public:
  void open(const QString &) override {}
  void close() override {}

  bool write(LogLevel::Level level, const QString &message) override
  {
    const int levelValue = static_cast<int>(level);
    if (levelValue < 0 || levelValue > static_cast<int>(LogLevel::Level::Verbose)) {
      return true;
    }
    if (g_logSubscriberCount.load(std::memory_order_acquire) <= 0) {
      return true;
    }

    QMutexLocker locker(&g_logTargetMutex);
    CoreIpcV1Server *target = g_logTarget;
    const quint64 generation = g_logTargetGeneration;
    if (!target) {
      return true;
    }
    // 日志可能来自任意线程：投递回服务端线程；销毁/换代后丢弃。
    QMetaObject::invokeMethod(
        target,
        [target, generation, levelValue, message]() {
          CoreIpcV1Server *current = nullptr;
          {
            QMutexLocker inner(&g_logTargetMutex);
            if (g_logTarget == target && g_logTargetGeneration == generation) {
              current = target;
            }
          }
          if (current) {
            current->onLogMessage(levelValue, message);
          }
        },
        Qt::QueuedConnection
    );
    return true;
  }
};

QString generateToken()
{
  QString token;
  token.reserve(64);
  for (int i = 0; i < 4; ++i) {
    const quint64 value = QRandomGenerator::system()->generate64();
    token += QStringLiteral("%1").arg(value, 16, 16, QLatin1Char('0'));
  }
  return token;
}

bool writeTokenFile(const QString &path, const QString &token, QString *error)
{
  const QFileInfo info(path);
  if (!QDir().mkpath(info.absolutePath())) {
    if (error) {
      *error = QStringLiteral("cannot create token directory");
    }
    return false;
  }

  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    if (error) {
      *error = file.errorString();
    }
    return false;
  }
  file.write(token.toUtf8() + '\n');
  if (!file.commit()) {
    if (error) {
      *error = file.errorString();
    }
    return false;
  }
  // Unix 下收紧为 0600；Windows 位于当前用户目录，权限位仅影响只读属性。
  QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  return true;
}

bool constantTimeEquals(const QByteArray &left, const QByteArray &right)
{
  if (left.size() != right.size()) {
    return false;
  }
  unsigned char diff = 0;
  for (int i = 0; i < left.size(); ++i) {
    diff |= static_cast<unsigned char>(left.at(i)) ^ static_cast<unsigned char>(right.at(i));
  }
  return diff == 0;
}

QJsonValue normalizedId(const QJsonObject &object)
{
  return object.contains(QStringLiteral("id")) ? object.value(QStringLiteral("id"))
                                               : QJsonValue(QJsonValue::Null);
}

QJsonObject makeError(const QJsonValue &id, const QString &code, const QString &message)
{
  return QJsonObject{
      {QStringLiteral("v"), CoreIpcV1Server::kProtocolVersion},
      {QStringLiteral("id"), id},
      {QStringLiteral("ok"), false},
      {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}},
  };
}

const QStringList &commandNames()
{
  static const QStringList names{
      QStringLiteral("hello"),
      QStringLiteral("ping"),
      QStringLiteral("state.get"),
      QStringLiteral("event.subscribe"),
      QStringLiteral("event.unsubscribe"),
      QStringLiteral("log.subscribe"),
      QStringLiteral("log.unsubscribe"),
      QStringLiteral("core.stop"),
  };
  return names;
}

const QStringList &logLevelNames()
{
  static const QStringList names{
      QStringLiteral("FATAL"), QStringLiteral("ERROR"), QStringLiteral("WARNING"),
      QStringLiteral("INFO"),  QStringLiteral("DEBUG"), QStringLiteral("VERBOSE"),
  };
  return names;
}

} // namespace

QString ipcV1ServerName()
{
  return QString::fromUtf8(kCoreIpcV1Name);
}

QString ipcV1TokenPath()
{
  const QString overridePath = qEnvironmentVariable("SEVENVALLEYS_IPC_V1_TOKEN_FILE");
  if (!overridePath.isEmpty()) {
    return overridePath;
  }
  QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
  if (base.isEmpty()) {
    base = QDir::homePath();
  }
  return QDir(base).absoluteFilePath(QStringLiteral("SevenValleys/ipc-v1.token"));
}

CoreIpcV1Server::CoreIpcV1Server(const Config &config, QObject *parent)
    : QObject(parent),
      m_config(config),
      m_startedAtUtc(QDateTime::currentDateTimeUtc())
{
}

CoreIpcV1Server::~CoreIpcV1Server()
{
  {
    QMutexLocker locker(&g_logTargetMutex);
    if (g_logTarget == this) {
      g_logTarget = nullptr;
      ++g_logTargetGeneration;
    }
  }

  for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
    if (it->logLevel >= 0) {
      g_logSubscriberCount.fetch_sub(1, std::memory_order_acq_rel);
    }
  }
  m_clients.clear();

  if (m_server) {
    m_server->close();
  }
}

bool CoreIpcV1Server::isListening() const
{
  return m_server && m_server->isListening();
}

bool CoreIpcV1Server::start()
{
  if (m_server) {
    return isListening();
  }

  if (m_config.serverName.isEmpty()) {
    m_config.serverName = ipcV1ServerName();
  }
  if (m_config.tokenFile.isEmpty()) {
    m_config.tokenFile = ipcV1TokenPath();
  }

  m_token = generateToken();
  QString error;
  if (!writeTokenFile(m_config.tokenFile, m_token, &error)) {
    LOG_ERR(
        "core ipc v1 failed to write token file (%s): %s", qPrintable(m_config.tokenFile), qPrintable(error)
    );
    return false;
  }

  m_server = new QLocalServer(this);
  // 与 legacy 一致：内核可能以服务/提权身份运行，访问控制由 token 承担（见协议文档 §4）。
  m_server->setSocketOptions(QLocalServer::WorldAccessOption);
  connect(m_server, &QLocalServer::newConnection, this, &CoreIpcV1Server::handleNewConnection);
  QLocalServer::removeServer(m_config.serverName);
  if (!m_server->listen(m_config.serverName)) {
    LOG_ERR(
        "core ipc v1 failed to listen on %s: %s", qPrintable(m_config.serverName),
        qPrintable(m_server->errorString())
    );
    m_server->deleteLater();
    m_server = nullptr;
    return false;
  }

  LOG_INFO(
      "core ipc v1 server listening on %s (token file: %s)", qPrintable(m_config.serverName),
      qPrintable(m_config.tokenFile)
  );

  if (m_config.captureLogs) {
    {
      QMutexLocker locker(&g_logTargetMutex);
      g_logTarget = this;
      ++g_logTargetGeneration;
      m_logGeneration = g_logTargetGeneration;
    }
    if (!g_logOutputterInstalled) {
      g_logOutputterInstalled = true;
      CLOG->insert(new CoreIpcV1LogOutputter()); // NOSONAR - adopted by Log
    }
  }

  return true;
}

void CoreIpcV1Server::observeLegacyMessage(const QString &command, const QString &args)
{
  if (command == QStringLiteral("connectionState")) {
    m_hasConnectionState = true;
    m_connectionState = args;
  } else if (command == QStringLiteral("connectedClients")) {
    m_connectedClients =
        args.isEmpty() ? QStringList() : args.split(QLatin1Char(','), Qt::SkipEmptyParts);
  } else if (command == QStringLiteral("secureSocket")) {
    m_securityLevel = args;
  }

  broadcastEvent(command, args);
}

void CoreIpcV1Server::onLogMessage(int level, const QString &message)
{
  if (level < 0 || level > static_cast<int>(LogLevel::Level::Verbose) || m_clients.isEmpty()) {
    return;
  }

  const QString levelName = LogLevel::toOption(level);
  const QJsonObject data{
      {QStringLiteral("level"), levelName},
      {QStringLiteral("message"), message.left(kMaxLogMessageChars)},
  };
  const QJsonObject event{
      {QStringLiteral("v"), kProtocolVersion},
      {QStringLiteral("event"), QStringLiteral("log")},
      {QStringLiteral("data"), data},
  };
  const QByteArray line = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';

  bool wrote = false;
  for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
    if (it->authenticated && it->logLevel >= 0 && level <= it->logLevel) {
      it.key()->write(line);
      wrote = true;
    }
  }
  if (wrote) {
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
      if (it->authenticated && it->logLevel >= 0 && level <= it->logLevel) {
        it.key()->flush();
      }
    }
  }
}

void CoreIpcV1Server::handleNewConnection()
{
  while (QLocalSocket *socket = m_server->nextPendingConnection()) {
    if (m_clients.size() >= qMax(1, m_config.maxClients)) {
      sendJson(
          socket,
          makeError(QJsonValue(QJsonValue::Null), QStringLiteral("too_many_connections"),
                    QStringLiteral("too many concurrent connections"))
      );
      socket->flush();
      socket->disconnectFromServer();
      socket->deleteLater();
      LOG_WARN("core ipc v1 rejected connection: too many connections");
      continue;
    }

    m_clients.insert(socket, ClientState{});
    connect(socket, &QLocalSocket::readyRead, this, &CoreIpcV1Server::handleReadyRead);
    connect(socket, &QLocalSocket::disconnected, this, &CoreIpcV1Server::handleDisconnected);
    connect(socket, &QLocalSocket::errorOccurred, this, &CoreIpcV1Server::handleErrorOccurred);

    if (m_config.authTimeoutMs > 0) {
      QTimer::singleShot(m_config.authTimeoutMs, socket, [this, socket]() {
        const auto it = m_clients.constFind(socket);
        if (it == m_clients.constEnd() || it->authenticated) {
          return;
        }
        closeWithError(
            socket, QJsonValue(QJsonValue::Null), QStringLiteral("auth_timeout"),
            QStringLiteral("authentication not completed in time")
        );
      });
    }
  }
}

void CoreIpcV1Server::handleReadyRead()
{
  auto *socket = qobject_cast<QLocalSocket *>(sender());
  if (!socket || !m_clients.contains(socket)) {
    return;
  }
  m_clients[socket].buffer.append(socket->readAll());

  while (true) {
    if (!m_clients.contains(socket)) {
      return;
    }
    auto &state = m_clients[socket];

    const int newlineIndex = state.buffer.indexOf('\n');
    if (newlineIndex < 0) {
      if (state.buffer.size() > kMaxMessageBytes) {
        closeWithError(
            socket, QJsonValue(QJsonValue::Null), QStringLiteral("message_too_large"),
            QStringLiteral("message exceeds 262144 bytes")
        );
      }
      return;
    }

    QByteArray line = state.buffer.left(newlineIndex);
    state.buffer.remove(0, newlineIndex + 1);
    while (line.endsWith('\r')) {
      line.chop(1);
    }
    if (line.size() > kMaxMessageBytes) {
      closeWithError(
          socket, QJsonValue(QJsonValue::Null), QStringLiteral("message_too_large"),
          QStringLiteral("message exceeds 262144 bytes")
      );
      return;
    }
    if (line.trimmed().isEmpty()) {
      continue;
    }

    processLine(socket, line);
    if (!m_clients.contains(socket)) {
      return;
    }
  }
}

void CoreIpcV1Server::handleDisconnected()
{
  auto *socket = qobject_cast<QLocalSocket *>(sender());
  if (!socket || !m_clients.contains(socket)) {
    return;
  }
  removeClient(socket);
  socket->deleteLater();
}

void CoreIpcV1Server::handleErrorOccurred()
{
  auto *socket = qobject_cast<QLocalSocket *>(sender());
  if (!socket || !m_clients.contains(socket)) {
    return;
  }
  LOG_DEBUG("core ipc v1 client socket error: %d", static_cast<int>(socket->error()));
  removeClient(socket);
  socket->deleteLater();
}

void CoreIpcV1Server::processLine(QLocalSocket *socket, const QByteArray &line)
{
  QJsonParseError parseError;
  const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
    sendError(
        socket, QJsonValue(QJsonValue::Null), QStringLiteral("bad_request"),
        QStringLiteral("invalid JSON object")
    );
    return;
  }

  const QJsonObject object = document.object();
  const QJsonValue id = normalizedId(object);
  if (object.contains(QStringLiteral("id")) && !id.isString() && !id.isDouble() && !id.isNull() &&
      !id.isUndefined()) {
    sendError(
        socket, QJsonValue(QJsonValue::Null), QStringLiteral("bad_request"),
        QStringLiteral("id must be a string, number or null")
    );
    return;
  }

  if (!object.value(QStringLiteral("cmd")).isString()) {
    sendError(socket, id, QStringLiteral("bad_request"), QStringLiteral("cmd must be a string"));
    return;
  }
  const QString command = object.value(QStringLiteral("cmd")).toString();

  QJsonObject params;
  if (object.contains(QStringLiteral("params")) && !object.value(QStringLiteral("params")).isNull()) {
    if (!object.value(QStringLiteral("params")).isObject()) {
      sendError(socket, id, QStringLiteral("bad_request"), QStringLiteral("params must be an object"));
      return;
    }
    params = object.value(QStringLiteral("params")).toObject();
  }

  const auto stateIt = m_clients.constFind(socket);
  if (stateIt == m_clients.constEnd()) {
    return;
  }

  if (!stateIt->authenticated) {
    if (command == QStringLiteral("hello")) {
      handleHello(socket, id, params);
    } else {
      closeWithError(
          socket, id, QStringLiteral("unauthenticated"),
          QStringLiteral("hello with a valid token is required before this command")
      );
    }
    return;
  }

  if (command == QStringLiteral("hello")) {
    sendError(
        socket, id, QStringLiteral("already_authenticated"),
        QStringLiteral("connection is already authenticated")
    );
    return;
  }

  if (m_stopping) {
    sendError(socket, id, QStringLiteral("shutting_down"), QStringLiteral("core is stopping"));
    return;
  }

  if (command == QStringLiteral("ping")) {
    sendOk(
        socket, id,
        QJsonObject{
            {QStringLiteral("pong"), true},
            {QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        }
    );
  } else if (command == QStringLiteral("state.get")) {
    sendOk(socket, id, stateSnapshot());
  } else if (command == QStringLiteral("event.subscribe")) {
    m_clients[socket].eventsSubscribed = true;
    sendOk(socket, id, QJsonObject{{QStringLiteral("subscribed"), true}});
  } else if (command == QStringLiteral("event.unsubscribe")) {
    m_clients[socket].eventsSubscribed = false;
    sendOk(socket, id, QJsonObject{{QStringLiteral("subscribed"), false}});
  } else if (command == QStringLiteral("log.subscribe")) {
    handleLogSubscribe(socket, id, params);
  } else if (command == QStringLiteral("log.unsubscribe")) {
    auto it = m_clients.find(socket);
    if (it != m_clients.end() && it->logLevel >= 0) {
      it->logLevel = -1;
      g_logSubscriberCount.fetch_sub(1, std::memory_order_acq_rel);
    }
    sendOk(socket, id, QJsonObject{{QStringLiteral("subscribed"), false}});
  } else if (command == QStringLiteral("core.stop")) {
    handleCoreStop(socket, id);
  } else {
    sendError(
        socket, id, QStringLiteral("unknown_command"), QStringLiteral("unknown command: %1").arg(command)
    );
  }
}

void CoreIpcV1Server::handleHello(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &params)
{
  auto it = m_clients.find(socket);
  if (it == m_clients.end()) {
    return;
  }
  if (it->authenticated) {
    sendError(
        socket, id, QStringLiteral("already_authenticated"),
        QStringLiteral("connection is already authenticated")
    );
    return;
  }

  if (params.contains(QStringLiteral("protocol"))) {
    const QJsonValue protocol = params.value(QStringLiteral("protocol"));
    if (!protocol.isDouble() || protocol.toInt(-1) != kProtocolVersion) {
      closeWithError(
          socket, id, QStringLiteral("unsupported_protocol"),
          QStringLiteral("unsupported protocol version (expected 1)")
      );
      return;
    }
  }

  const QJsonValue tokenValue = params.value(QStringLiteral("token"));
  if (!tokenValue.isString() || tokenValue.toString().isEmpty()) {
    closeWithError(
        socket, id, QStringLiteral("invalid_params"), QStringLiteral("token must be a non-empty string")
    );
    return;
  }

  if (!constantTimeEquals(tokenValue.toString().toUtf8(), m_token.toUtf8())) {
    LOG_WARN("core ipc v1 client failed authentication");
    closeWithError(socket, id, QStringLiteral("unauthorized"), QStringLiteral("invalid token"));
    return;
  }

  it->authenticated = true;

  const QJsonObject data{
      {QStringLiteral("protocol"), kProtocolVersion},
      {QStringLiteral("pid"), static_cast<double>(QCoreApplication::applicationPid())},
      {QStringLiteral("mode"),
       m_config.mode.isEmpty() ? QStringLiteral("unknown") : m_config.mode},
      {QStringLiteral("startedAt"), m_startedAtUtc.toString(Qt::ISODateWithMs)},
      {QStringLiteral("uptimeSec"),
       static_cast<double>(m_startedAtUtc.msecsTo(QDateTime::currentDateTimeUtc()) / 1000)},
      {QStringLiteral("version"), versionObject()},
      {QStringLiteral("commands"), QJsonArray::fromStringList(commandNames())},
  };
  sendOk(socket, id, data);
}

void CoreIpcV1Server::handleLogSubscribe(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &params)
{
  QString levelName = QStringLiteral("INFO");
  if (params.contains(QStringLiteral("level"))) {
    const QJsonValue levelValue = params.value(QStringLiteral("level"));
    if (!levelValue.isString()) {
      sendError(socket, id, QStringLiteral("invalid_params"), QStringLiteral("level must be a string"));
      return;
    }
    levelName = levelValue.toString().toUpper();
    if (!logLevelNames().contains(levelName)) {
      sendError(
          socket, id, QStringLiteral("invalid_params"),
          QStringLiteral("level must be one of FATAL, ERROR, WARNING, INFO, DEBUG, VERBOSE")
      );
      return;
    }
  }

  const int level = logLevelNames().indexOf(levelName);
  auto it = m_clients.find(socket);
  if (it == m_clients.end()) {
    return;
  }
  if (it->logLevel < 0) {
    g_logSubscriberCount.fetch_add(1, std::memory_order_acq_rel);
  }
  it->logLevel = level;

  sendOk(
      socket, id,
      QJsonObject{{QStringLiteral("subscribed"), true}, {QStringLiteral("level"), levelName}}
  );
}

void CoreIpcV1Server::handleCoreStop(QLocalSocket *socket, const QJsonValue &id)
{
  if (m_stopping) {
    sendError(socket, id, QStringLiteral("shutting_down"), QStringLiteral("core is already stopping"));
    return;
  }
  m_stopping = true;

  sendOk(socket, id, QJsonObject{{QStringLiteral("stopping"), true}});

  const QJsonObject bye{
      {QStringLiteral("v"), kProtocolVersion},
      {QStringLiteral("event"), QStringLiteral("bye")},
      {QStringLiteral("data"), QString()},
  };
  const QByteArray line = QJsonDocument(bye).toJson(QJsonDocument::Compact) + '\n';
  for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
    if (it->authenticated) {
      it.key()->write(line);
      it.key()->flush();
    }
  }

  QTimer::singleShot(50, this, [this]() { Q_EMIT stopProcessRequested(); });
}

void CoreIpcV1Server::sendJson(QLocalSocket *socket, const QJsonObject &object) const
{
  const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
  socket->write(line);
  socket->flush();
}

void CoreIpcV1Server::sendOk(QLocalSocket *socket, const QJsonValue &id, const QJsonObject &data) const
{
  sendJson(
      socket,
      QJsonObject{
          {QStringLiteral("v"), kProtocolVersion},
          {QStringLiteral("id"), id},
          {QStringLiteral("ok"), true},
          {QStringLiteral("data"), data},
      }
  );
}

void CoreIpcV1Server::sendError(
    QLocalSocket *socket, const QJsonValue &id, const QString &code, const QString &message
) const
{
  sendJson(socket, makeError(id, code, message));
}

void CoreIpcV1Server::closeWithError(
    QLocalSocket *socket, const QJsonValue &id, const QString &code, const QString &message
)
{
  sendError(socket, id, code, message);
  socket->flush();
  removeClient(socket);
  socket->disconnectFromServer();
  socket->deleteLater();
}

void CoreIpcV1Server::removeClient(QLocalSocket *socket)
{
  auto it = m_clients.find(socket);
  if (it == m_clients.end()) {
    return;
  }
  if (it->logLevel >= 0) {
    g_logSubscriberCount.fetch_sub(1, std::memory_order_acq_rel);
  }
  m_clients.erase(it);
}

void CoreIpcV1Server::broadcastEvent(const QString &event, const QString &data)
{
  if (m_clients.isEmpty()) {
    return;
  }
  const QJsonObject object{
      {QStringLiteral("v"), kProtocolVersion},
      {QStringLiteral("event"), event},
      {QStringLiteral("data"), data},
  };
  const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';

  bool wrote = false;
  for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
    if (it->authenticated && it->eventsSubscribed) {
      it.key()->write(line);
      wrote = true;
    }
  }
  if (wrote) {
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
      if (it->authenticated && it->eventsSubscribed) {
        it.key()->flush();
      }
    }
  }
}

QJsonObject CoreIpcV1Server::versionObject() const
{
  return QJsonObject{
      {QStringLiteral("brand"), QString::fromUtf8(kBrandVersion)},
      {QStringLiteral("version"), QString::fromUtf8(kVersion)},
      {QStringLiteral("gitSha"), QString::fromUtf8(kVersionGitSha)},
      {QStringLiteral("display"), QString::fromUtf8(kDisplayVersion)},
  };
}

QJsonObject CoreIpcV1Server::stateSnapshot() const
{
  return QJsonObject{
      {QStringLiteral("pid"), static_cast<double>(QCoreApplication::applicationPid())},
      {QStringLiteral("mode"), m_config.mode.isEmpty() ? QStringLiteral("unknown") : m_config.mode},
      {QStringLiteral("protocol"), kProtocolVersion},
      {QStringLiteral("startedAt"), m_startedAtUtc.toString(Qt::ISODateWithMs)},
      {QStringLiteral("uptimeSec"),
       static_cast<double>(m_startedAtUtc.msecsTo(QDateTime::currentDateTimeUtc()) / 1000)},
      {QStringLiteral("connectionState"),
       m_hasConnectionState ? QJsonValue(m_connectionState) : QJsonValue(QJsonValue::Null)},
      {QStringLiteral("connectedClients"), QJsonArray::fromStringList(m_connectedClients)},
      {QStringLiteral("securityLevel"), m_securityLevel},
      {QStringLiteral("version"), versionObject()},
  };
}

} // namespace deskflow::core::ipc
