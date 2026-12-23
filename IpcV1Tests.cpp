/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "IpcV1Tests.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSignalSpy>

#include <vector>

using namespace deskflow::core::ipc;

bool IpcV1Tests::connectClient(Client &client, int timeoutMs)
{
  client.socket.connectToServer(m_serverName);
  QElapsedTimer timer;
  timer.start();
  while (client.socket.state() != QLocalSocket::ConnectedState && timer.elapsed() < timeoutMs) {
    if (client.socket.state() == QLocalSocket::UnconnectedState && timer.elapsed() > 100) {
      return false;
    }
    QTest::qWait(5);
  }
  return client.socket.state() == QLocalSocket::ConnectedState;
}

void IpcV1Tests::sendJson(Client &client, const QJsonObject &object)
{
  client.socket.write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
  client.socket.flush();
}

void IpcV1Tests::sendRaw(Client &client, const QByteArray &raw)
{
  client.socket.write(raw);
  client.socket.flush();
}

QJsonObject IpcV1Tests::readMessage(Client &client, int timeoutMs)
{
  QElapsedTimer timer;
  timer.start();
  while (true) {
    const int index = client.buffer.indexOf('\n');
    if (index >= 0) {
      const QByteArray line = client.buffer.left(index);
      client.buffer.remove(0, index + 1);
      if (line.trimmed().isEmpty()) {
        continue;
      }
      QJsonParseError error;
      const QJsonDocument document = QJsonDocument::fromJson(line, &error);
      if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return {};
      }
      return document.object();
    }
    client.buffer += client.socket.readAll();
    if (client.buffer.indexOf('\n') >= 0) {
      continue;
    }
    if (timer.elapsed() >= timeoutMs) {
      return {};
    }
    QTest::qWait(5);
  }
}

bool IpcV1Tests::waitDisconnected(Client &client, int timeoutMs)
{
  QElapsedTimer timer;
  timer.start();
  while (client.socket.state() != QLocalSocket::UnconnectedState && timer.elapsed() < timeoutMs) {
    QTest::qWait(5);
  }
  return client.socket.state() == QLocalSocket::UnconnectedState;
}

QJsonObject IpcV1Tests::request(
    Client &client, const QString &cmd, const QJsonValue &id, const QJsonObject &params
)
{
  QJsonObject object{
      {QStringLiteral("v"), 1},
      {QStringLiteral("id"), id},
      {QStringLiteral("cmd"), cmd},
  };
  if (!params.isEmpty()) {
    object.insert(QStringLiteral("params"), params);
  }
  sendJson(client, object);
  return readMessage(client);
}

void IpcV1Tests::authenticate(Client &client)
{
  const QJsonObject response = request(
      client, QStringLiteral("hello"), QStringLiteral("auth"),
      QJsonObject{{QStringLiteral("token"), m_token}, {QStringLiteral("protocol"), 1}}
  );
  QVERIFY2(response.value(QStringLiteral("ok")).toBool(), "hello authentication failed");
}

void IpcV1Tests::initTestCase()
{
  m_log.setFilter(LogLevel::Level::Verbose);
  QVERIFY(m_tempDir.isValid());

  CoreIpcV1Server::Config config;
  m_serverName = QStringLiteral("deskflow-core-ipc-v1-test-%1").arg(QCoreApplication::applicationPid());
  config.serverName = m_serverName;
  config.tokenFile = m_tempDir.filePath(QStringLiteral("ipc-v1.token"));
  config.mode = QStringLiteral("server");
  config.captureLogs = true;

  m_server = std::make_unique<CoreIpcV1Server>(config);
  QVERIFY(m_server->start());
  QVERIFY(m_server->isListening());
  m_token = m_server->token();
}

void IpcV1Tests::cleanupTestCase()
{
  m_server.reset();
}

void IpcV1Tests::tokenFileGenerated()
{
  QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(m_token).hasMatch());

  QFile file(m_server->tokenFile());
  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(file.readAll()).trimmed(), m_token);
}

void IpcV1Tests::tokenRotatesOnRestart()
{
  CoreIpcV1Server::Config config;
  config.serverName = m_serverName + QStringLiteral("-rotate");
  config.tokenFile = m_tempDir.filePath(QStringLiteral("rotate.token"));
  config.mode = QStringLiteral("client");
  config.captureLogs = false;

  QString firstToken;
  {
    CoreIpcV1Server first(config);
    QVERIFY(first.start());
    firstToken = first.token();
    QVERIFY(!firstToken.isEmpty());
  }

  CoreIpcV1Server second(config);
  QVERIFY(second.start());
  QVERIFY(second.token() != firstToken);

  QFile file(config.tokenFile);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(file.readAll()).trimmed(), second.token());
}

void IpcV1Tests::unauthenticatedRejected()
{
  Client client;
  QVERIFY(connectClient(client));
  const QJsonObject response = request(client, QStringLiteral("ping"), 7);
  QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(response.value(QStringLiteral("id")).toInt(), 7);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("unauthenticated")
  );
  QVERIFY(waitDisconnected(client));
}

void IpcV1Tests::badTokenRejected()
{
  {
    Client client;
    QVERIFY(connectClient(client));
    const QJsonObject response = request(
        client, QStringLiteral("hello"), 1,
        QJsonObject{{QStringLiteral("token"), QString(64, QLatin1Char('0'))}}
    );
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
    QCOMPARE(
        response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
        QStringLiteral("unauthorized")
    );
    QVERIFY(waitDisconnected(client));
  }
  {
    Client client;
    QVERIFY(connectClient(client));
    const QJsonObject response = request(client, QStringLiteral("hello"), 2);
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
    QCOMPARE(
        response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
        QStringLiteral("invalid_params")
    );
    QVERIFY(waitDisconnected(client));
  }
}

void IpcV1Tests::helloAndPing()
{
  Client client;
  QVERIFY(connectClient(client));

  const QJsonObject hello = request(
      client, QStringLiteral("hello"), QStringLiteral("h1"),
      QJsonObject{{QStringLiteral("token"), m_token}, {QStringLiteral("protocol"), 1}}
  );
  QVERIFY(hello.value(QStringLiteral("ok")).toBool());
  QCOMPARE(hello.value(QStringLiteral("id")).toString(), QStringLiteral("h1"));

  const QJsonObject data = hello.value(QStringLiteral("data")).toObject();
  QCOMPARE(data.value(QStringLiteral("protocol")).toInt(), 1);
  QCOMPARE(data.value(QStringLiteral("mode")).toString(), QStringLiteral("server"));
  QVERIFY(data.value(QStringLiteral("version")).toObject().value(QStringLiteral("brand")).toString().startsWith(
      QStringLiteral("V")
  ));
  const QJsonArray commands = data.value(QStringLiteral("commands")).toArray();
  QVERIFY(commands.contains(QJsonValue(QStringLiteral("state.get"))));
  QVERIFY(commands.contains(QJsonValue(QStringLiteral("core.stop"))));

  const QJsonObject ping = request(client, QStringLiteral("ping"), QStringLiteral("p1"));
  QVERIFY(ping.value(QStringLiteral("ok")).toBool());
  QCOMPARE(ping.value(QStringLiteral("data")).toObject().value(QStringLiteral("pong")).toBool(), true);

  const QJsonObject unknown = request(client, QStringLiteral("no.such"), QStringLiteral("u1"));
  QCOMPARE(unknown.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(
      unknown.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("unknown_command")
  );

  const QJsonObject again = request(
      client, QStringLiteral("hello"), QStringLiteral("h2"),
      QJsonObject{{QStringLiteral("token"), m_token}}
  );
  QCOMPARE(again.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(
      again.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("already_authenticated")
  );
  QVERIFY(request(client, QStringLiteral("ping"), QStringLiteral("p2")).value(QStringLiteral("ok")).toBool());

  {
    Client other;
    QVERIFY(connectClient(other));
    const QJsonObject proto = request(
        other, QStringLiteral("hello"), 3,
        QJsonObject{{QStringLiteral("token"), m_token}, {QStringLiteral("protocol"), 2}}
    );
    QCOMPARE(proto.value(QStringLiteral("ok")).toBool(), false);
    QCOMPARE(
        proto.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
        QStringLiteral("unsupported_protocol")
    );
    QVERIFY(waitDisconnected(other));
  }
}

void IpcV1Tests::stateAndEvents()
{
  Client client;
  QVERIFY(connectClient(client));
  authenticate(client);

  QJsonObject state = request(client, QStringLiteral("state.get"), QStringLiteral("s0"));
  QVERIFY(state.value(QStringLiteral("ok")).toBool());
  QJsonObject data = state.value(QStringLiteral("data")).toObject();
  QVERIFY(data.value(QStringLiteral("connectionState")).isNull());
  QCOMPARE(data.value(QStringLiteral("connectedClients")).toArray().size(), 0);
  QCOMPARE(data.value(QStringLiteral("mode")).toString(), QStringLiteral("server"));

  m_server->observeLegacyMessage(QStringLiteral("connectionState"), QStringLiteral("Listening"));
  // 未订阅事件时只更新缓存，不推送 event；下一条必须是 state.get 响应。
  state = request(client, QStringLiteral("state.get"), QStringLiteral("s1"));
  QVERIFY(state.value(QStringLiteral("ok")).toBool());
  QCOMPARE(state.value(QStringLiteral("id")).toString(), QStringLiteral("s1"));
  QCOMPARE(
      state.value(QStringLiteral("data")).toObject().value(QStringLiteral("connectionState")).toString(),
      QStringLiteral("Listening")
  );

  const QJsonObject subscribe = request(client, QStringLiteral("event.subscribe"), QStringLiteral("e1"));
  QVERIFY(subscribe.value(QStringLiteral("ok")).toBool());
  QCOMPARE(
      subscribe.value(QStringLiteral("data")).toObject().value(QStringLiteral("subscribed")).toBool(), true
  );

  m_server->observeLegacyMessage(QStringLiteral("connectionState"), QStringLiteral("Connected"));
  m_server->observeLegacyMessage(QStringLiteral("connectedClients"), QStringLiteral("PC-A,PC-B"));
  m_server->observeLegacyMessage(QStringLiteral("secureSocket"), QStringLiteral("1.2"));

  const QJsonObject evState = readMessage(client);
  QCOMPARE(evState.value(QStringLiteral("event")).toString(), QStringLiteral("connectionState"));
  QCOMPARE(evState.value(QStringLiteral("data")).toString(), QStringLiteral("Connected"));

  const QJsonObject evClients = readMessage(client);
  QCOMPARE(evClients.value(QStringLiteral("event")).toString(), QStringLiteral("connectedClients"));
  QCOMPARE(evClients.value(QStringLiteral("data")).toString(), QStringLiteral("PC-A,PC-B"));

  const QJsonObject evSecure = readMessage(client);
  QCOMPARE(evSecure.value(QStringLiteral("event")).toString(), QStringLiteral("secureSocket"));
  QCOMPARE(evSecure.value(QStringLiteral("data")).toString(), QStringLiteral("1.2"));

  state = request(client, QStringLiteral("state.get"), QStringLiteral("s2"));
  data = state.value(QStringLiteral("data")).toObject();
  QCOMPARE(data.value(QStringLiteral("connectionState")).toString(), QStringLiteral("Connected"));
  const QJsonArray clients = data.value(QStringLiteral("connectedClients")).toArray();
  QCOMPARE(clients.size(), 2);
  QCOMPARE(clients.at(0).toString(), QStringLiteral("PC-A"));
  QCOMPARE(clients.at(1).toString(), QStringLiteral("PC-B"));
  QCOMPARE(data.value(QStringLiteral("securityLevel")).toString(), QStringLiteral("1.2"));

  const QJsonObject unsubscribe = request(client, QStringLiteral("event.unsubscribe"), QStringLiteral("e2"));
  QVERIFY(unsubscribe.value(QStringLiteral("ok")).toBool());

  m_server->observeLegacyMessage(QStringLiteral("connectionState"), QStringLiteral("Disconnected"));
  const QJsonObject ping = request(client, QStringLiteral("ping"), QStringLiteral("p3"));
  QVERIFY(ping.value(QStringLiteral("ok")).toBool());
  QCOMPARE(ping.value(QStringLiteral("id")).toString(), QStringLiteral("p3"));

  data = request(client, QStringLiteral("state.get"), QStringLiteral("s3"))
             .value(QStringLiteral("data"))
             .toObject();
  QCOMPARE(data.value(QStringLiteral("connectionState")).toString(), QStringLiteral("Disconnected"));
}

void IpcV1Tests::fragmentedAndMalformed()
{
  Client client;
  QVERIFY(connectClient(client));

  const QByteArray helloLine =
      QJsonDocument(QJsonObject{
                        {QStringLiteral("v"), 1},
                        {QStringLiteral("id"), 10},
                        {QStringLiteral("cmd"), QStringLiteral("hello")},
                        {QStringLiteral("params"),
                         QJsonObject{{QStringLiteral("token"), m_token}}},
                    })
          .toJson(QJsonDocument::Compact) +
      '\n';
  const int half = helloLine.size() / 2;
  sendRaw(client, helloLine.left(half));
  QTest::qWait(30);
  sendRaw(client, helloLine.mid(half));
  const QJsonObject hello = readMessage(client);
  QVERIFY(hello.value(QStringLiteral("ok")).toBool());

  sendRaw(client, "{not json\n");
  QJsonObject response = readMessage(client);
  QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("bad_request")
  );

  response = request(client, QStringLiteral("ping"), QStringLiteral("ok-after-bad"));
  QVERIFY(response.value(QStringLiteral("ok")).toBool());
  QCOMPARE(response.value(QStringLiteral("id")).toString(), QStringLiteral("ok-after-bad"));

  sendRaw(client, "{\"id\":true,\"cmd\":\"ping\"}\n");
  response = readMessage(client);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("bad_request")
  );

  sendRaw(client, "{\"id\":11,\"cmd\":\"ping\",\"params\":\"nope\"}\n");
  response = readMessage(client);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("bad_request")
  );
}

void IpcV1Tests::logSubscription()
{
  Client client;
  QVERIFY(connectClient(client));
  authenticate(client);

  QJsonObject response = request(
      client, QStringLiteral("log.subscribe"), QStringLiteral("l0"),
      QJsonObject{{QStringLiteral("level"), QStringLiteral("LOUD")}}
  );
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("invalid_params")
  );

  response = request(
      client, QStringLiteral("log.subscribe"), QStringLiteral("l1"),
      QJsonObject{{QStringLiteral("level"), QStringLiteral("INFO")}}
  );
  QVERIFY(response.value(QStringLiteral("ok")).toBool());
  QCOMPARE(
      response.value(QStringLiteral("data")).toObject().value(QStringLiteral("level")).toString(),
      QStringLiteral("INFO")
  );

  LOG_INFO("ipc-v1-log-marker-info");
  const QJsonObject logEvent = readMessage(client);
  QCOMPARE(logEvent.value(QStringLiteral("event")).toString(), QStringLiteral("log"));
  QCOMPARE(logEvent.value(QStringLiteral("data")).toObject().value(QStringLiteral("level")).toString(), QStringLiteral("INFO"));
  QVERIFY(logEvent.value(QStringLiteral("data")).toObject().value(QStringLiteral("message")).toString().contains(
      QStringLiteral("ipc-v1-log-marker-info")
  ));

  // 订阅 INFO 时 DEBUG 不应被推送：下一条消息必须仍是 ping 的响应。
  LOG_DEBUG("ipc-v1-log-marker-debug");
  response = request(client, QStringLiteral("ping"), QStringLiteral("after-debug"));
  QVERIFY(response.value(QStringLiteral("ok")).toBool());
  QCOMPARE(response.value(QStringLiteral("id")).toString(), QStringLiteral("after-debug"));

  response = request(client, QStringLiteral("log.unsubscribe"), QStringLiteral("l2"));
  QVERIFY(response.value(QStringLiteral("ok")).toBool());

  LOG_INFO("ipc-v1-log-marker-unsubscribed");
  response = request(client, QStringLiteral("ping"), QStringLiteral("after-unsub"));
  QVERIFY(response.value(QStringLiteral("ok")).toBool());
  QCOMPARE(response.value(QStringLiteral("id")).toString(), QStringLiteral("after-unsub"));
}

void IpcV1Tests::oversizedLineRejected()
{
  Client client;
  QVERIFY(connectClient(client));
  sendRaw(client, QByteArray(300 * 1024, 'x'));

  const QJsonObject response = readMessage(client, 5000);
  QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("message_too_large")
  );
  QVERIFY(waitDisconnected(client, 5000));
}

void IpcV1Tests::connectionLimit()
{
  std::vector<std::unique_ptr<Client>> clients;
  for (int i = 0; i < 16; ++i) {
    auto client = std::make_unique<Client>();
    QVERIFY(connectClient(*client));
    clients.push_back(std::move(client));
  }

  Client extra;
  extra.socket.connectToServer(m_serverName);
  const QJsonObject response = readMessage(extra, 3000);
  QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
  QCOMPARE(
      response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
      QStringLiteral("too_many_connections")
  );
  QVERIFY(waitDisconnected(extra));

  clients.clear();
  QTest::qWait(100);

  Client fresh;
  QVERIFY(connectClient(fresh));
  authenticate(fresh);
  QVERIFY(request(fresh, QStringLiteral("ping"), QStringLiteral("fresh")).value(QStringLiteral("ok")).toBool());
}

void IpcV1Tests::coreStop()
{
  Client client;
  QVERIFY(connectClient(client));
  authenticate(client);

  QSignalSpy spy(m_server.get(), &CoreIpcV1Server::stopProcessRequested);
  QVERIFY(spy.isValid());

  const QJsonObject response = request(client, QStringLiteral("core.stop"), QStringLiteral("stop-1"));
  QVERIFY(response.value(QStringLiteral("ok")).toBool());
  QCOMPARE(
      response.value(QStringLiteral("data")).toObject().value(QStringLiteral("stopping")).toBool(), true
  );

  const QJsonObject bye = readMessage(client);
  QCOMPARE(bye.value(QStringLiteral("event")).toString(), QStringLiteral("bye"));
  QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2000);
}

QTEST_MAIN(IpcV1Tests)
