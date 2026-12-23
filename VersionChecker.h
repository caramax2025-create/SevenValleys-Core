/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/updater/Manifest.h"

#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

class VersionChecker : public QObject
{
  Q_OBJECT
public:
  explicit VersionChecker(QObject *parent = nullptr);
  void checkLatest() const;
  // 提升为 public：供 QA harness / 联调直接调用（语义与一期逐段数值比较完全一致，P2 §2.4）。
  static int compareVersions(const QString &left, const QString &right);
public Q_SLOTS:
  void replyFinished(QNetworkReply *reply);
Q_SIGNALS:
  void updateFound(const QString &version);
  // 二期：响应为合法 JSON manifest 时发出（不下载、不写盘）。
  void manifestReady(const Manifest &manifest);

private:
  QNetworkAccessManager *m_network = nullptr;
};
