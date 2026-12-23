/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/Log.h"
#include "deskflow/ipc/CoreIpcV1Server.h"

#include <QLocalSocket>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

class IpcV1Tests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void cleanupTestCase();
  void tokenFileGenerated();
  void tokenRotatesOnRestart();
  void unauthenticatedRejected();
  void badTokenRejected();
  void helloAndPing();
  void stateAndEvents();
  void fragmentedAndMalformed();
  void logSubscription();
  void oversizedLineRejected();
  void connectionLimit();
  void coreStop();

private:
  struct Client
  {
    QLocalSocket socket;
    QByteArray buffer;
  };

  bool connectClient(Client &client, int timeoutMs = 3000);
  void sendJson(Client &client, const QJsonObject &object);
  void sendRaw(Client &client, const QByteArray &raw);
  QJsonObject readMessage(Client &client, int timeoutMs = 3000);
  bool waitDisconnected(Client &client, int timeoutMs = 3000);
  QJsonObject request(
      Client &client, const QString &cmd, const QJsonValue &id, const QJsonObject &params = {}
  );
  void authenticate(Client &client);

  QTemporaryDir m_tempDir;
  QString m_serverName;
  std::unique_ptr<deskflow::core::ipc::CoreIpcV1Server> m_server;
  QString m_token;
  Log m_log;
};
