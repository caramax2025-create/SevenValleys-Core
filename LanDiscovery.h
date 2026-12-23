/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

class QUdpSocket;
class QTimer;

namespace deskflow::gui {

/**
 * @brief 局域网内自动发现服务器（UDP 广播，端口 24802）。
 *
 * 客户端发一个探测包，局域网里处于「服务器模式」的七谷智能会回复自己的 IP 和计算机名，
 * 客户端因此不需要再手填 IP。
 */
class LanDiscovery : public QObject
{
  Q_OBJECT

public:
  static constexpr quint16 kPort = 24802;

  explicit LanDiscovery(QObject *parent = nullptr);
  ~LanDiscovery() override;

  /** 绑定 UDP 端口并开始监听 */
  bool start();

  /** 是否回应别人的探测（一般只有服务器模式才回应） */
  void setResponderCheck(std::function<bool()> check);

  /** 发现功能开关（关闭后既不探测也不回应） */
  void setEnabled(bool enabled);
  [[nodiscard]] bool isEnabled() const;

  /** 广播探测，1.5 秒内收集回复 */
  void probe();

Q_SIGNALS:
  void probeFinished(const QStringList &ips, const QStringList &names);

private:
  void onDatagram();

  QUdpSocket *m_socket = nullptr;
  std::function<bool()> m_responderCheck;
  bool m_enabled = true;
  QStringList m_ips;
  QStringList m_names;
  bool m_probing = false;
};

} // namespace deskflow::gui
