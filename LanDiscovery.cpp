/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "net/LanDiscovery.h"

#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QTimer>
#include <QUdpSocket>

namespace deskflow::gui {

namespace {
// 探测包 / 回复包前缀，避免被同端口的其它程序误判
constexpr char kProbe[] = "SVDP?1";
constexpr char kReply[] = "SVDP!1|";
} // namespace

LanDiscovery::LanDiscovery(QObject *parent) : QObject(parent)
{
}

LanDiscovery::~LanDiscovery()
{
}

bool LanDiscovery::start()
{
  if (m_socket)
    return m_socket->state() == QAbstractSocket::BoundState;

  m_socket = new QUdpSocket(this);
  if (!m_socket->bind(QHostAddress::AnyIPv4, kPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
    qWarning("lan discovery: cannot bind udp %u: %s", kPort, qPrintable(m_socket->errorString()));
    m_socket->deleteLater();
    m_socket = nullptr;
    return false;
  }
  connect(m_socket, &QUdpSocket::readyRead, this, [this] { onDatagram(); });
  return true;
}

void LanDiscovery::setResponderCheck(std::function<bool()> check)
{
  m_responderCheck = std::move(check);
}

void LanDiscovery::setEnabled(bool enabled)
{
  m_enabled = enabled;
}

bool LanDiscovery::isEnabled() const
{
  return m_enabled;
}

void LanDiscovery::onDatagram()
{
  if (!m_socket)
    return;

  while (m_socket->hasPendingDatagrams()) {
    const QNetworkDatagram datagram = m_socket->receiveDatagram();
    const QByteArray data = datagram.data();

    if (data.startsWith(QByteArray(kReply))) {
      // 别人的回复：记录 IP + 计算机名
      const QString name = QString::fromUtf8(data.mid(int(qstrlen(kReply)))).trimmed();
      const QString ip = datagram.senderAddress().toString();
      if (ip.isEmpty() || ip == QLatin1String("0.0.0.0"))
        continue;
      if (!m_ips.contains(ip)) {
        m_ips << ip;
        m_names << name;
      }
      continue;
    }

    if (data.startsWith(QByteArray(kProbe))) {
      if (!m_enabled)
        continue;
      if (m_responderCheck && !m_responderCheck())
        continue;
      // 只有服务器才需要被别人发现
      const QByteArray reply = QByteArray(kReply) + QHostInfo::localHostName().toUtf8();
      m_socket->writeDatagram(reply, datagram.senderAddress(), datagram.senderPort());
    }
  }
}

void LanDiscovery::probe()
{
  if (!m_enabled || !m_socket)
    return;

  m_ips.clear();
  m_names.clear();
  m_probing = true;

  m_socket->writeDatagram(QByteArray(kProbe), QHostAddress::Broadcast, kPort);

  QTimer::singleShot(1500, this, [this] {
    if (!m_probing)
      return;
    m_probing = false;
    Q_EMIT probeFinished(m_ips, m_names);
  });
}

} // namespace deskflow::gui
