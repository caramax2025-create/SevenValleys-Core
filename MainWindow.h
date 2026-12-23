/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2024 - 2026 Chris Rizzitello <sithord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2024 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2008 Volker Lanz <vl@fidra.de>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QHash>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QListWidget>
#include <QMainWindow>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QProcess>
#include <QRegularExpression>
#include <QSystemTrayIcon>
#include <QUrl>

#include "VersionChecker.h"
#include "gui/updater/Manifest.h"
#include "gui/updater/UpdaterController.h"
#include "dialogs/UpdateProgressDialog.h"
#include "config/ServerConfig.h"
#include "gui/core/CoreProcess.h"
#include "gui/core/NetworkMonitor.h"
#include "net/Fingerprint.h"
#include "net/LanDiscovery.h"
#include "transfer/ClipboardFileBridge.h"
#include "transfer/EdgeDropStrip.h"
#include "transfer/FileTransfer.h"

#ifdef Q_OS_MACOS
#include "gui/OSXHelpers.h"
#endif

class QAction;
class QCheckBox;
class QDragEnterEvent;
class QDropEvent;
class QMenu;
class QLocalServer;
class QTimer;
class QProcess;
class QTcpSocket;

class DeskflowApplication;
class LogDock;
class StatusBar;
class CloudAuthClient;

namespace Ui {
class MainWindow;
}

namespace deskflow::gui::ipc {
class DaemonIpcClient;
}

class MainWindow : public QMainWindow
{
  using ConnectionState = deskflow::core::ConnectionState;
  using CoreMode = Settings::CoreMode;
  using CoreProcess = deskflow::gui::CoreProcess;
  using NetworkMonitor = deskflow::gui::NetworkMonitor;
  using ProcessState = deskflow::core::ProcessState;

  Q_OBJECT

public:
  enum class LogLevel
  {
    Error,
    Info
  };

public:
  explicit MainWindow();
  ~MainWindow() override;

  [[nodiscard]] CoreMode coreMode() const
  {
    return m_coreProcess.mode();
  }
  void open();
  ServerConfig &serverConfig()
  {
    return m_serverConfig;
  }

  /// 设置标题栏显示的已登录账号（邮箱）
  void setAccount(const QString &email);

  void hide();

protected:
  void changeEvent(QEvent *e) override;
  void showEvent(QShowEvent *e) override;
  bool eventFilter(QObject *obj, QEvent *event) override;
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dropEvent(QDropEvent *event) override;
  /** 无边框窗口的边框热区：WM_NCHITTEST 交给系统做缩放 */
  bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
  void sendFileToPeer(const QStringList &paths = {}, bool forClipboard = false);
  QString transferPeerHost();
  /** 不弹框的版本：优先用已连接的对端地址，取不到返回空 */
  QString transferPeerHostNoPrompt();
  /** 从当前 core 的 TCP 连接里推断对端 IP（不依赖日志） */
  QString detectPeerIpFromCore();
  /** 本机复制了文件/文件夹时自动推送到对端并写回对方剪贴板 */
  void onClipboardFilesCopied(const QStringList &paths);
  /** 局域网服务器自动发现 */
  void setupDiscovery();
  void runDiscovery();
  /** 屏幕边缘投放条：把文件拖到本屏边缘松手即发到对端 */
  void setupEdgeDrop();
  void setupDashboard();
  void onDiscoveryFinished(const QStringList &ips, const QStringList &names);
  /**
   * @brief updateText Update all text not in the UI
   */
  void updateText();
  void toggleLogVisible(bool visible);
  // 按日志当前可见状态把窗口设成「收起基准」或「基准+固定面板高度」，幂等，可随时调用
  void applyLogWindowSize();
  // 落盘用的窗口几何：日志展开时只记「收起基准」尺寸，避免把撑高的高度写成下次的基准
  QRect windowGeometryForSave() const;

  void settingsChanged(const QString &key = QString());
  void serverConfigSaving();
  void coreProcessError(CoreProcess::Error error);
  void coreConnectionStateChanged(ConnectionState state);
  void coreProcessStateChanged(ProcessState state);

  void trayIconActivated(QSystemTrayIcon::ActivationReason reason);
  void serverConnectionConfigureClient(const QString &clientName);

  void clearSettings();
  void openAboutDialog();
  void openGetNewVersionUrl() const;
  void openSettings();
  void startCore();
  void stopCore();
  void onToggleCoreClicked();
  bool saveServerConfig();
  void resetCore();

  void showMyFingerprint();
  void updateSecurityIcon(bool visible);
  void updateNetworkInfo();

  void coreModeToggled(bool checked);
  void updateModeControls();
  void updateModeControlLabels();
  std::unique_ptr<Ui::MainWindow> ui;

  void createMenuBar();
  void setupTrayIcon();
  void applyConfig();
  void setTrayIcon();
  void handleUnrecognisedClient(const QString &clientName);
  void handleConnectionRefused(deskflow::core::ConnectionRefusal reason);
  void handlePeerFingerprint(const QString &fingerprint);
  void handleMissingKeyboardLayouts(const QString &layouts);
  void closeEvent(QCloseEvent *event) override;
  bool maybeHideToTray();
  void secureSocket(bool secureSocket);
  void connectSlots();
  void handleLogLine(const QString &line);
  void updateFingerprintButton();
  void updateComputerName();
  void saveSettings() const;
  void showConfigureServer(const QString &message);
  void showConfigureClient();
  void restoreWindow();
  void setupControls();
  void showFirstConnectedMessage();
  void showTickerMessage(const QString &text);
  void tickTicker();
  void updateStatus();
  void showAndActivate();
  void showHostNameEditor();
  void setHostName();
  void daemonIpcClientConnectionFailed();
  void toggleCanRunCore(bool enableButtons);
  void remoteHostChanged(const QString &newRemoteHost);
  void updateIpLabel(const QStringList &addresses);
  void updateTimeoutDelay(int newDelay);
  void setHelpFilePath();
  void showHelpViewer() const;

  // V3.55 账号体系：退出登录（清会话并重新弹出登录框）
  void logout();
  // 用量心跳回调：额度用尽时拦截核心
  void onUsageReported(int totalSeconds, bool allowed, bool ok, const QString &message);
  // 账号等级查询回调：更新标题栏等级胶囊与剩余时间
  void onAccountStateReady(const QString &level, int dailyLimitSeconds, int todaySeconds);
  void refreshAccountChipText();
  bool canRunCore() const;

  // 二期自动升级：manifest 到达 -> 确认框 -> UpdaterController；按钮点击按会话内 manifest 有效性分支。
  void onManifestReady(const Manifest &manifest);
  void onUpdateConfirmRequired(const Manifest &manifest);
  void onUpdateStage(const QString &stage, int percent);
  void onUpdateSucceeded(const QString &version);
  void onUpdateFailed(const QString &userMessage);
  void onRequestUpdateVersion();

  /**
   * @brief trustedFingerprintDatabase get the FingerprintDatabase for the trusted clients or trusted servers.
   * @return The path to the trusted fingerprint file
   */
  QString trustedFingerprintDatabase() const;

  /**
   * @brief generateCertificate Generate a new certificate
   * @return true when successful
   */
  bool generateCertificate();

  Fingerprint m_fingerprint;

  void serverClientsChanged(const QStringList &clients);

  inline static const auto m_guiSocketName = QStringLiteral("deskflow-gui");
  inline static const auto m_nameRegEx = QRegularExpression(QStringLiteral("^[\\w\\-_\\.]{0,255}$"));

  VersionChecker m_versionChecker;
  UpdaterController m_updater;
  Manifest m_lastManifest;      // 本次会话最近一次有效 manifest
  bool m_hasValidManifest = false;
  // 最近一次 manifest 是否触发强制门槛（当前版本低于 minSupportedVersion）；
  // 供手动入口/确认框构造与 quitRequested 分支共享，避免多处重复比较。
  bool m_lastManifestMandatory = false;
  QPointer<UpdateProgressDialog> m_updateProgress;
  bool m_secureSocket = false;
  bool m_saveOnExit = true;
  bool m_forceQuit = false;
  bool m_clientErrorVisible = false;
  ServerConfig m_serverConfig;
  deskflow::gui::CoreProcess m_coreProcess;
  QSet<QString> m_ignoredClients;
  bool m_newClientPromptShowing = false;
  bool m_serverConfigDialogVisible = false;
  QSize m_expandedSize = QSize();
  QStringList m_checkedClients;
  QStringList m_checkedServers;
  QSystemTrayIcon *m_trayIcon = nullptr;
  QLocalServer *m_guiDupeChecker = nullptr;
  deskflow::gui::ipc::DaemonIpcClient *m_daemonIpcClient = nullptr;

  deskflow::gui::FileTransfer m_fileTransfer;
  deskflow::gui::ClipboardFileBridge m_clipBridge;
  deskflow::gui::EdgeDropStrip *m_edgeStrip = nullptr;
  QTimer *m_edgeTimer = nullptr;
  QLabel *m_peerName = nullptr;
  QLabel *m_peerIp = nullptr;
  QLabel *m_linkState = nullptr;
  QLabel *m_localChip = nullptr;
  QLabel *m_peerChip = nullptr;
  QLabel *m_peerStatus = nullptr;
  QLabel *m_peerLast = nullptr;
  QLabel *m_uptime = nullptr;
  QLabel *m_queueCount = nullptr;
  QLabel *m_queueEmpty = nullptr;
  QLabel *m_clock = nullptr;
  QLabel *m_accountChip = nullptr; // V3.55 标题栏账号胶囊（邮箱 + 等级 + 剩余时间）
  QLabel *m_levelChip = nullptr;   // 等级徽章：管理员 / VIP / 试用
  QString m_accountEmail;         // 当前登录邮箱
  QString m_accountLevel;         // admin / vip / trial
  int m_accountDailyLimit = 3600; // 每日额度秒数，0 为无限制
  int m_accountTodaySeconds = 0;  // 今日已用秒数
  CloudAuthClient *m_usageClient = nullptr; // 用量心跳客户端
  QTimer *m_usageTimer = nullptr;            // 每 30 秒上报用量
  bool m_quotaExceeded = false;              // 今日额度已用尽（拦截核心）
  int m_usageSeconds = 0;                    // 今日已用秒数（服务端返回）
  QLabel *m_net = nullptr;
  QLabel *m_cpu = nullptr;
  QLabel *m_arcLatency = nullptr;
  QLabel *m_peerOs = nullptr;
  QLabel *m_peerLink = nullptr;
  QLabel *m_peerDot = nullptr;
  QLabel *m_peerUptime = nullptr;
  QLabel *m_peerNet = nullptr;
  QLabel *m_peerCpu = nullptr;
  QLabel *m_receiveSub = nullptr;
  QLabel *m_tileEdgeSub = nullptr;
  QLabel *m_tileAutoSub = nullptr;
  // 界面内消息滚动提示条（替代阻塞式「已连接」弹窗）
  QWidget *m_tickerBar = nullptr;
  QLabel *m_tickerLabel = nullptr;
  QTimer *m_tickerTimer = nullptr;
  QStringList m_tickerQueue;
  int m_tickerX = 0;
  QPushButton *m_btnReceive = nullptr;
  QListWidget *m_txList = nullptr;
  QHash<QString, QListWidgetItem *> m_txRows;
  QHash<QString, QProgressBar *> m_txBars;
  QHash<QString, QLabel *> m_txStatus;
  QHash<QString, QLabel *> m_txPct;
  QHash<QString, QLabel *> m_txSizes;
  bool m_dragHeld = false;
  bool m_dragArmed = false;
  bool m_dragDone = false;
  QPoint m_dragPressPos;
  QStringList m_dragPaths;
  qint64 m_lastDropSentMs = 0;
  QStringList m_lastDropSentPaths;
  deskflow::gui::LanDiscovery *m_discovery = nullptr;
  QCheckBox *m_cbDiscovery = nullptr;
  QStringList m_discoveredIps;
  QStringList m_pendingClipPaths;
  QString m_lastServerClientIp;
  QString m_detectedPeerHost;

  // 对端在线判定：周期性 TCP 探活 core 端口，比从日志里抓 IP 可靠
  QTcpSocket *m_probe = nullptr;
  QTimer *m_probeWatch = nullptr;
  bool m_peerReachable = false;
  bool m_probeRoundOk = false;
  int m_probeTick = 0;
  // 服务器模式下对端是客户端，不会监听端口，只能看本机 core 端口上有没有 ESTABLISHED 连接
  QProcess *m_netProc = nullptr;
  QString m_serverPeerIp;
  int m_netTick = 0;
  // 对端卡“运行时长”记的是本次连接从建立到现在，断开就清零（0 表示当前未连接）
  qint64 m_peerLinkedMs = 0;

  LogDock *m_logDock;
  StatusBar *m_statusBar = nullptr;

  // Window Menu
  QMenu *m_menuFile = nullptr;
  QMenu *m_menuEdit = nullptr;
  QMenu *m_menuView = nullptr;
  QMenu *m_menuHelp = nullptr;

  // Window Actions
  QAction *m_actionAbout = nullptr;
  QAction *m_actionMinimize = nullptr;
  QAction *m_actionQuit = nullptr;
  QAction *m_actionTrayQuit = nullptr;
  QAction *m_actionRestore = nullptr;
  QAction *m_actionSettings = nullptr;
  QAction *m_actionStartCore = nullptr;
  QAction *m_actionRestartCore = nullptr;
  QAction *m_actionStopCore = nullptr;
  QAction *m_actionShowHelp = nullptr;
  QAction *m_actionSendFile = nullptr;

  // Network monitoring
  NetworkMonitor *m_networkMonitor = nullptr;
  QString m_currentIpAddress;

  // Server IP strategy optimization
  QStringList m_serverStartIPs;
  QString m_serverStartSuggestedIP;
  QUrl m_helpPath;
};
