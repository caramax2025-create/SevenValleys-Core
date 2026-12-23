/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2024 - 2026 Chris Rizzitello <sithord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2024 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2008 Volker Lanz <vl@fidra.de>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "MainWindow.h"
#include "ui_MainWindow.h"

#include "Diagnostic.h"
#include "StyleUtils.h"

#include "dialogs/AboutDialog.h"
#include "dialogs/AuthDialog.h"
#include "dialogs/CloudAuthClient.h"
#include "dialogs/ClientConfigDialog.h"
#include "dialogs/FingerprintDialog.h"
#include "dialogs/HelpDialog.h"
#include "dialogs/ServerConfigDialog.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/UpdateConfirmDialog.h"
#include "dialogs/UpdateProgressDialog.h"

#include "gui/updater/PendingState.h"

#include "common/PlatformInfo.h"
#include "common/Settings.h"
#include "common/UrlConstants.h"
#include "common/VersionGate.h"
#include "common/VersionInfo.h"
#include "gui/Messages.h"
#include "gui/TlsUtility.h"
#include "gui/core/CoreProcess.h"
#include "gui/ipc/DaemonIpcClient.h"
#include "gui/widgets/LogDock.h"
#include "transfer/DropDestination.h"
#include "net/FingerprintDatabase.h"
#include "widgets/StatusBar.h"

#include <QFrame>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QIcon>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <QGradient>
#include <QProgressBar>
#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMimeData>
#include <QUrl>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QTcpSocket>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QGuiApplication>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSettings>
#include <QCoreApplication>
#include <QTimer>
#include <QCursor>
#include <QEvent>
#include <QDateTime>
#include <QStandardPaths>
#include <QSysInfo>
#include <QMouseEvent>
#include <QWindow>
#include <QGraphicsDropShadowEffect>
#include <QScrollArea>

#include <memory>
#include <utility>
#include <vector>

namespace {
/** 文件通道的诊断日志：出问题时看一眼就能知道卡在哪一步 */
void appendFileLog(const QString &text)
{
  QString base = qEnvironmentVariable("LOCALAPPDATA");
  if (base.isEmpty())
    base = QDir::homePath();
  const QString dir = QDir(base).absoluteFilePath(QStringLiteral("七谷智能"));
  QDir().mkpath(dir);
  QFile f(QDir(dir).absoluteFilePath(QStringLiteral("filetransfer.log")));
  if (!f.open(QIODevice::Append | QIODevice::Text))
    return;
  f.write(QStringLiteral("%1 %2\n").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), text).toUtf8());
}

/** 日志面板展开时比「收起基准」多出来的高度。
 *  必须用固定值：以前取 m_logDock->sizeHint()，它会随日志行数/字体变化，
 *  于是每开合一次基准就抬一点，窗口被越点越高。 */
// 日志面板展开高度也按 80% 缩放（原 236px）
constexpr int kLogPanelHeight = 189;

// V3.55 主界面缩到 80%：不用 QT_SCALE_FACTOR（非整数 DPR 会让文字重采样发虚），
// 而是在 DPR=1 下把窗口、控件尺寸、布局间距和样式表 px 统一乘 0.8，文字按整数像素渲染更清晰。
constexpr qreal kMainScale = 0.8;
inline int ms(int v) { return qRound(v * kMainScale); }

QString scaleMainStyle(const QString &style)
{
  static const QRegularExpression re(QStringLiteral("(\\d+(?:\\.\\d+)?)px"));
  QString out;
  int last = 0;
  auto it = re.globalMatch(style);
  while (it.hasNext()) {
    const auto m = it.next();
    out += style.mid(last, m.capturedStart() - last);
    out += QString::number(ms(m.captured(1).toInt())) + QStringLiteral("px");
    last = m.capturedEnd();
  }
  out += style.mid(last);
  return out;
}

void scaleMainLayout(QLayout *l)
{
  if (!l)
    return;
  int lm, lt, lr, lb;
  l->getContentsMargins(&lm, &lt, &lr, &lb);
  l->setContentsMargins(ms(lm), ms(lt), ms(lr), ms(lb));
  l->setSpacing(ms(l->spacing()));
  for (int i = 0; i < l->count(); ++i)
    if (QLayout *sub = l->itemAt(i)->layout())
      scaleMainLayout(sub);
}

void scaleMainWidget(QWidget *w)
{
  if (!w)
    return;

  QFont f = w->font();
  if (f.pointSizeF() > 0)
    f.setPointSizeF(f.pointSizeF() * kMainScale);
  else if (f.pixelSize() > 0)
    f.setPixelSize(ms(f.pixelSize()));
  w->setFont(f);

  const auto scaleDim = [](int v) { return v < 0 ? v : ms(v); };
  w->setMinimumSize(scaleDim(w->minimumWidth()), scaleDim(w->minimumHeight()));
  if (w->maximumWidth() != QWIDGETSIZE_MAX || w->maximumHeight() != QWIDGETSIZE_MAX)
    w->setMaximumSize(scaleDim(w->maximumWidth()), scaleDim(w->maximumHeight()));

  scaleMainLayout(w->layout());

  const QString ss = w->styleSheet();
  if (!ss.isEmpty())
    w->setStyleSheet(scaleMainStyle(ss));

  for (QWidget *c : w->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
    scaleMainWidget(c);
}
} // namespace

// 开机自启：写的是当前用户的 Run 键，和「服务器配置」「偏好设置」里的同名开关共用同一个值
namespace {
const auto kAutoRunKey =
    QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
const auto kAutoRunName = QStringLiteral("SevenValleys");

bool isAutoRunEnabled()
{
  const QSettings runKey(kAutoRunKey, QSettings::NativeFormat);
  return !runKey.value(kAutoRunName).toString().isEmpty();
}

bool setAutoRunEnabled(bool enabled)
{
  QSettings runKey(kAutoRunKey, QSettings::NativeFormat);
  if (enabled) {
    const auto exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    runKey.setValue(kAutoRunName, QStringLiteral("\"%1\" --autostart").arg(exe));
  } else {
    runKey.remove(kAutoRunName);
  }
  runKey.sync();
  return runKey.status() == QSettings::NoError && isAutoRunEnabled() == enabled;
}
} // namespace

namespace {
/** 卡旧版检测前必须自行校验四段数字：VersionChecker::compareVersions 对非法串返回 -1，直接用会误报。 */
bool isValidFourPartVersion(const QString &version)
{
  static const QRegularExpression pattern(QStringLiteral(
      "\\A(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,7})\\z"));
  return pattern.match(version).hasMatch();
}

/** 与 UpdateConfirmDialog 一致的暗色星空配色，供升级相关 QMessageBox 复用。 */
QString darkMessageBoxStyle()
{
  return QStringLiteral(
      "QMessageBox { background: #0B1220; color: #E7F3FA; }"
      "QLabel { color: #E7F3FA; }"
      "QPushButton { background: #16283F; color: #C9DCF0; border: 1px solid #274257; "
      "border-radius: 6px; padding: 6px 18px; }"
      "QPushButton:hover { background: #1D3A5C; color: #E4FFFF; }");
}
} // namespace

#if defined(Q_OS_MACOS)
#include <ApplicationServices/ApplicationServices.h>
#endif

#if defined(Q_OS_WIN)
// 仅仅为了 GetAsyncKeyState：判断左键是否按着（只在拖拽时显示边缘投放条）
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <iphlpapi.h>
#endif

using namespace deskflow::gui;

MainWindow::MainWindow()
    : ui{std::make_unique<Ui::MainWindow>()},
      m_coreProcess(m_serverConfig),
      m_trayIcon{new QSystemTrayIcon(this)},
      m_guiDupeChecker{new QLocalServer(this)},
      m_daemonIpcClient{new ipc::DaemonIpcClient(this)},
      m_logDock{new LogDock(this)},
      m_statusBar{new StatusBar(this)},
      m_menuFile{new QMenu(this)},
      m_menuEdit{new QMenu(this)},
      m_menuView{new QMenu(this)},
      m_menuHelp{new QMenu(this)},
      m_actionAbout{new QAction(this)},
      m_actionMinimize{new QAction(this)},
      m_actionQuit{new QAction(this)},
      m_actionTrayQuit{new QAction(this)},
      m_actionRestore{new QAction(this)},
      m_actionSettings{new QAction(this)},
      m_actionStartCore{new QAction(this)},
      m_actionRestartCore{new QAction(this)},
      m_actionStopCore{new QAction(this)},
      m_actionShowHelp{new QAction(this)},
      m_actionSendFile{new QAction(this)},
      m_networkMonitor{new NetworkMonitor(this)},
      m_usageClient{new CloudAuthClient(this)},
      m_usageTimer{new QTimer(this)}
{
  ui->setupUi(this);

  setWindowIcon(QIcon::fromTheme(kRevFqdnName));

  // ---- 用量心跳：核心运行时每 30 秒上报一次；服务端累计今日用量并判定额度 ----
  connect(m_usageClient, &CloudAuthClient::usageReported,
          this, &MainWindow::onUsageReported);
  connect(m_usageClient, &CloudAuthClient::accountStateReady, this,
          [this](const CloudAuthClient::AccountState &s) {
            onAccountStateReady(s.level, s.dailyLimitSeconds, s.todaySeconds);
          });
  m_usageTimer->setInterval(30 * 1000);
  connect(m_usageTimer, &QTimer::timeout, this, [this]() {
    // 仅核心运行时计入使用时长；同时先查一次当前用量做超额判定
    m_usageClient->reportUsage(m_coreProcess.isStarted() ? 30 : 0);
  });
  m_usageTimer->start();
  // 启动即查一次今日已用（上报 0 秒，不增加用量）
  QTimer::singleShot(1200, this, [this]() { m_usageClient->reportUsage(0); });

  addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
  // 日志区原来是系统白底，和深色仪表盘是两块割裂的面，这里统一成深色
  m_logDock->setStyleSheet(QStringLiteral(
      "QDockWidget{background:#0A1421;color:#9FD3E8;}"
      "QDockWidget::title{background:#0C1B2D;color:#9FD3E8;padding:4px 8px;}"
      "QPlainTextEdit,QTextEdit{background:#08131F;color:#B9CEDF;border:1px solid #1B3552;"
      "selection-background-color:#1B4A66;selection-color:#E4FFFF;}"
      "QLineEdit{background:#0C1B2D;color:#E7F3FA;border:1px solid #1D3A5C;border-radius:6px;padding:2px 6px;}"
      "QLabel{color:#8FA6BF;}"
      "QPushButton{color:#C9DCF0;}"
      "QPushButton:hover{color:#E4FFFF;}"
  ));

  // Setup Actions
  // About 页面按品牌要求隐藏：不进菜单、也不进 macOS 应用菜单
  m_actionAbout->setMenuRole(QAction::NoRole);
  m_actionAbout->setVisible(false);

  m_actionMinimize->setIcon(QIcon::fromTheme(QStringLiteral("window-minimize-pip")));
  m_actionRestore->setIcon(QIcon::fromTheme(QStringLiteral("window-restore-pip")));

  if (!deskflow::platform::isWindows()) {
    m_actionQuit->setShortcut(QKeySequence::Quit);
    m_actionTrayQuit->setShortcut(QKeySequence::Quit);
  }

  m_actionQuit->setIcon(QIcon::fromTheme("application-exit"));
  m_actionQuit->setMenuRole(QAction::QuitRole);

  m_actionTrayQuit->setIcon(QIcon::fromTheme("application-exit"));
  m_actionTrayQuit->setMenuRole(QAction::NoRole);

  m_actionSettings->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
  m_actionSettings->setMenuRole(QAction::PreferencesRole);
  m_actionSettings->setShortcut(QKeySequence::Preferences);

  m_actionStartCore->setIcon(QIcon::fromTheme(QStringLiteral("system-run")));
  m_actionStartCore->setMenuRole(QAction::NoRole);

  m_actionRestartCore->setVisible(false);
  m_actionRestartCore->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
  m_actionRestartCore->setMenuRole(QAction::NoRole);

  m_actionStopCore->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::ProcessStop));
  m_actionStopCore->setMenuRole(QAction::NoRole);

  m_actionShowHelp->setIcon(QIcon::fromTheme(QStringLiteral("question")));
  m_actionShowHelp->setMenuRole(QAction::NoRole);
  m_actionShowHelp->setShortcut(QKeySequence::HelpContents);

  m_actionSendFile->setIcon(QIcon::fromTheme(QStringLiteral("document-send")));
  m_actionSendFile->setMenuRole(QAction::NoRole);
  m_actionSendFile->setText(tr("发送文件…"));

  setAcceptDrops(true);
  m_fileTransfer.start();
  connect(&m_fileTransfer, &FileTransfer::sendFinished, this, [this](bool ok, const QString &message) {
    m_logDock->appendLine(ok ? QStringLiteral("[文件] %1").arg(message) : QStringLiteral("[文件] 失败：%1").arg(message));
    if (ok)
      showTickerMessage(QStringLiteral("✓ 文件发送成功：%1").arg(message));
    // 发送成功不再弹右下角气泡：文件已经在路上，提示多余；失败才提醒。
    // V3.55：底层 socket 的原始错误（如「连接被拒绝」）含义模糊，包装成明确可操作的中文提示，
    // 并附上技术原因，避免用户误以为是账号或软件本身出问题。
    if (!ok && m_trayIcon && m_trayIcon->isVisible()) {
      const QString friendly =
          tr("文件发送失败：%1。请确认对方已打开本软件、两台电脑网络互通、且接收端口未被防火墙占用。").arg(message);
      m_trayIcon->showMessage(kAppName, friendly, QSystemTrayIcon::Warning, 6000);
    }
  });
  connect(&m_fileTransfer, &FileTransfer::receiveFinished, this, [this](const QString &path) {
    const auto name = QFileInfo(path).fileName();
    appendFileLog(QStringLiteral("received: %1").arg(path));
    m_logDock->appendLine(QStringLiteral("[文件] 已接收 %1").arg(path));
    showTickerMessage(QStringLiteral("✓ 已接收文件：%1").arg(name));
    // 接收完成不弹气泡：文件已经在桌面/接收目录里，右下角提示是多余干扰
  });
  connect(&m_fileTransfer, &FileTransfer::clipFilesReady, this, [this](const QStringList &paths) {
    appendFileLog(QStringLiteral("clip-ready: %1").arg(paths.join(QStringLiteral(" | "))));
    if (m_clipBridge.setFilesToClipboard(paths)) {
      m_logDock->appendLine(tr("[文件] 已就绪，可在这台电脑直接 Ctrl+V 粘贴：%1").arg(paths.join(QStringLiteral("、"))));
      if (m_trayIcon && m_trayIcon->isVisible())
        m_trayIcon->showMessage(kAppName, tr("收到的文件已放进剪贴板，直接按 Ctrl+V 粘贴即可"), QSystemTrayIcon::Information, 5000);
    } else {
      m_logDock->appendLine(tr("[文件] 已保存到 %1").arg(FileTransfer::currentBaseDir()));
    }
  });
  connect(&m_clipBridge, &ClipboardFileBridge::filesCopied, this, [this](const QStringList &paths) {
    onClipboardFilesCopied(paths);
  });
  connect(&m_fileTransfer, &FileTransfer::notification, this, [this](const QString &title, const QString &body) {
    appendFileLog(QStringLiteral("notice: %1 / %2").arg(title, body));
    m_logDock->appendLine(QStringLiteral("[文件] %1：%2").arg(title, body));
  });
  connect(&m_fileTransfer, &FileTransfer::sendFinished, this, [this](bool ok, const QString &message) {
    appendFileLog(QStringLiteral("send-finished: ok=%1 %2").arg(ok ? 1 : 0).arg(message));
  });
  m_clipBridge.start();
  m_fileTransfer.setDialogParent(this);

  // Setup the Instance Checking
  // In case of a previous crash remove first
  QLocalServer::removeServer(m_guiSocketName);
  m_guiDupeChecker->listen(m_guiSocketName);

  createMenuBar();
  setupControls();
  setupDiscovery();
  setupEdgeDrop();
  updateText();
  connectSlots();
  setupTrayIcon();
  updateComputerName();
  setHelpFilePath();

  qDebug().noquote() << "active settings path:" << Settings::settingsPath();

  // Force generation of a certificate on the host
  if (TlsUtility::isEnabled()) {
    if (Settings::value(Settings::Security::KeySize).toInt() < 2048) {
      QMessageBox::information(
          this, kAppName,
          tr("当前 TLS 密钥长度低于最小要求，将自动生成一把 2048 位新密钥。")
      );
      Settings::setValue(Settings::Security::KeySize, 2048);
    }
    if (!TlsUtility::isCertValid()) {
      generateCertificate();
    } else {
      m_fingerprint = {QCryptographicHash::Sha256, TlsUtility::certFingerprint()};
    }
  }

  applyConfig();
  m_statusBar->setSecurityIcon(TlsUtility::isEnabled());
  restoreWindow();

  // DPR=1 下统一缩放主界面（控件/间距/样式表 px），避免 QT_SCALE_FACTOR 的非整数 DPR 让文字发虚。
  scaleMainWidget(this);

  // 深色仪表盘比旧布局宽：restoreWindow() 会按旧 sizeHint 把窗口锁成固定尺寸，
  // 这里清掉 min/max 并按“屏幕可用区域”给默认尺寸。
  setMinimumSize(ms(980), ms(660));
  setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  const auto avail = QGuiApplication::primaryScreen()->availableGeometry();
  // 收起基准只能是「设计默认尺寸」，绝不能读 size()：
  // 启动时若日志是展开的，布局已经把窗口撑到旧高度，读 size() 会把展开高度当成基准。
  const QSize baseSize(qMin(ms(1180), avail.width() - 8), qMin(ms(800), avail.height() - 4));
  resize(baseSize);
  m_expandedSize = baseSize;
  QTimer::singleShot(0, this, [this] {
    setMinimumSize(ms(980), ms(660));
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    applyLogWindowSize();
  });

#ifdef Q_OS_WIN
  // 无边框窗口的四角圆角：Win11 才生效，其它系统调用无效但不影响运行
  QTimer::singleShot(0, this, [this] {
    const DWORD pref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(
        reinterpret_cast<HWND>(winId()), static_cast<DWMWINDOWATTRIBUTE>(33), &pref, sizeof(pref)
    );
  });
#endif

  // 启动后保证窗口是正常显示、并在最前面：避免出现“装了没反应、其实落在最小化”的情况
  QTimer::singleShot(0, this, [this] {
    if (isMinimized())
      showNormal();
    raise();
    activateWindow();
  });

#ifdef Q_OS_MACOS
  // Route native quits (Cmd+Q / Apple menu Quit / Dock "Quit") to the usual close-to-tray decision instead.
  installQuitHandler([this] { return !maybeHideToTray(); });
#endif
}
MainWindow::~MainWindow()
{
  // Stop network monitoring
  if (m_networkMonitor) {
    m_networkMonitor->stopMonitoring();
  }

  m_guiDupeChecker->close();
  m_coreProcess.cleanup();
}

void MainWindow::restoreWindow()
{
  auto windowGeometry = Settings::value(Settings::Gui::WindowGeometry).toRect();
  const auto totalGeometry = QGuiApplication::primaryScreen()->availableGeometry();
  if (!windowGeometry.isValid()) {
    adjustSize();
    windowGeometry = geometry();
  }
  // 旧版本保存的是未缩放的 1180×800；迁移到 80% 尺寸，避免 showAndActivate() 再次
  // 调 restoreWindow() 时把刚缩好的窗口又撑回原尺寸。
  if (windowGeometry.width() > ms(1180) + 40 || windowGeometry.height() > ms(800) + 40)
    windowGeometry.setSize(QSize(ms(windowGeometry.width()), ms(windowGeometry.height())));
  setGeometry(windowGeometry);
  m_expandedSize = geometry().size();

  if (!totalGeometry.contains(windowGeometry)) {
    QRect screenGeometry = QGuiApplication::primaryScreen()->geometry();
    move(screenGeometry.center() - rect().center());
  }

  if (!Settings::value(Settings::Gui::LogExpanded).toBool())
    resize(size()); // 不再 setFixedSize：尺寸统一由 applyLogWindowSize 校正
}

void MainWindow::setupControls()
{
  secureSocket(false);

  ui->btnConfigureServer->setIcon(QIcon::fromTheme(QStringLiteral("configure")));
  ui->btnConfigureClient->setIcon(QIcon::fromTheme(QStringLiteral("configure")));

  if (Settings::value(Settings::Core::LastVersion).toString() != kVersion) {
    Settings::setValue(Settings::Core::LastVersion, kVersion);
  }

  if (!Settings::value(Settings::Gui::LogExpanded).toBool()) {
    m_logDock->hide();
  }

  ui->serverOptions->setVisible(false);
  ui->clientOptions->setVisible(false);

  const auto coreMode = Settings::value(Settings::Core::CoreMode).value<Settings::CoreMode>();
  ui->rbModeClient->setChecked(coreMode == Settings::CoreMode::Client);
  ui->rbModeServer->setChecked(coreMode == Settings::CoreMode::Server);

  ui->lineEditName->setValidator(new QRegularExpressionValidator(m_nameRegEx, this));
  ui->lineEditName->setVisible(false);
  ui->lineEditName->installEventFilter(this);

  if (deskflow::platform::isMac()) {
    ui->rbModeServer->setAttribute(Qt::WA_MacShowFocusRect, false);
    ui->rbModeClient->setAttribute(Qt::WA_MacShowFocusRect, false);
    ui->btnSaveServerConfig->setFixedWidth(ui->btnSaveServerConfig->height());
  } else {
    ui->btnSaveServerConfig->setIconSize(QSize(22, 22));
  }
  setStatusBar(m_statusBar);
  setupDashboard();
}

//////////////////////////////////////////////////////////////////////////////
// Begin slots
//////////////////////////////////////////////////////////////////////////////

// remember: using queued connection allows the render loop to run before
// executing the slot. the default is to instantly call the slot when the
// signal is emitted from the thread that owns the receiver's object.
void MainWindow::connectSlots()
{
  connect(Settings::instance(), &Settings::serverSettingsChanged, this, &MainWindow::serverConfigSaving);
  connect(Settings::instance(), &Settings::settingsChanged, this, &MainWindow::settingsChanged);

  connect(&m_coreProcess, &CoreProcess::error, this, &MainWindow::coreProcessError);
  connect(&m_coreProcess, &CoreProcess::logLine, this, &MainWindow::handleLogLine);
  connect(
      &m_coreProcess, &CoreProcess::processStateChanged, this, &MainWindow::coreProcessStateChanged,
      Qt::QueuedConnection
  );
  connect(&m_coreProcess, &CoreProcess::connectionStateChanged, this, &MainWindow::coreConnectionStateChanged);
  connect(&m_coreProcess, &CoreProcess::secureSocket, this, &MainWindow::secureSocket);
  connect(
      &m_coreProcess, &CoreProcess::daemonIpcClientConnectionFailed, this, &MainWindow::daemonIpcClientConnectionFailed
  );
  connect(&m_coreProcess, &CoreProcess::securityLevelChanged, m_statusBar, &StatusBar::setSecurityLevel);

  connect(m_actionAbout, &QAction::triggered, this, &MainWindow::openAboutDialog);
  connect(m_actionMinimize, &QAction::triggered, this, &MainWindow::hide);

  // 菜单/托盘里的「退出」要真的退出，先立旗再 close()，否则会被「收进托盘」拦下
  connect(m_actionQuit, &QAction::triggered, this, [this] {
    m_forceQuit = true;
    close();
  });
  connect(m_actionTrayQuit, &QAction::triggered, this, [this] {
    m_forceQuit = true;
    close();
  });
  connect(m_actionRestore, &QAction::triggered, this, &MainWindow::showAndActivate);
  connect(m_actionSettings, &QAction::triggered, this, &MainWindow::openSettings);
  connect(m_actionStartCore, &QAction::triggered, this, &MainWindow::startCore);
  connect(m_actionRestartCore, &QAction::triggered, this, &MainWindow::resetCore);
  connect(m_actionStopCore, &QAction::triggered, this, &MainWindow::stopCore);
  connect(m_actionShowHelp, &QAction::triggered, this, &MainWindow::showHelpViewer);
  connect(m_actionSendFile, &QAction::triggered, this, [this] { sendFileToPeer(); });

  // Mac os tray will only show a menu
  if (!deskflow::platform::isMac())
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, &MainWindow::trayIconActivated);

  connect(&m_coreProcess, &CoreProcess::connectedClientsChanged, this, &MainWindow::serverClientsChanged);
  connect(&m_coreProcess, &CoreProcess::unrecognisedClient, this, &MainWindow::handleUnrecognisedClient);
  connect(&m_coreProcess, &CoreProcess::connectionRefused, this, &MainWindow::handleConnectionRefused);
  connect(&m_coreProcess, &CoreProcess::retryIn, this, &MainWindow::updateTimeoutDelay);
  connect(&m_coreProcess, &CoreProcess::peerFingerprint, this, &MainWindow::handlePeerFingerprint);
  connect(&m_coreProcess, &CoreProcess::missingKeyboardLayouts, this, &MainWindow::handleMissingKeyboardLayouts);

  // 启动/停止按钮：只连一次到统一分派槽，槽内按 processState() 决定 start 还是 stop。
  // 旧实现是 clicked -> QAction::trigger 的 signal-to-signal，再靠状态切换时 disconnect/connect
  // 在两个 action 间倒换；一旦某次状态切换没走到，disconnect 失效，点击就永远只走 startCore
  // （服务端"启动按钮按了还是启动、无法停止"的回归根因）。统一分派槽消除该脆弱切换。
  connect(ui->btnToggleCore, &QPushButton::clicked, this, &MainWindow::onToggleCoreClicked, Qt::UniqueConnection);

  connect(ui->btnRestartCore, &QPushButton::clicked, this, &MainWindow::resetCore);

  connect(ui->cbHostname->lineEdit(), &QLineEdit::returnPressed, ui->btnToggleCore, &QPushButton::click);
  connect(ui->cbHostname, &QComboBox::editTextChanged, this, &MainWindow::remoteHostChanged);

  connect(ui->btnSaveServerConfig, &QPushButton::clicked, this, &MainWindow::saveServerConfig);
  connect(ui->btnConfigureServer, &QPushButton::clicked, this, [this] { showConfigureServer(""); });
  connect(ui->btnConfigureClient, &QPushButton::clicked, this, [this] { showConfigureClient(); });
  connect(ui->lblComputerName, &QLabel::linkActivated, this, &MainWindow::openSettings);

  connect(ui->rbModeServer, &QRadioButton::toggled, this, &MainWindow::coreModeToggled);
  connect(ui->rbModeClient, &QRadioButton::toggled, this, &MainWindow::coreModeToggled);

  connect(m_logDock->toggleViewAction(), &QAction::toggled, this, &MainWindow::toggleLogVisible);

  connect(m_statusBar, &StatusBar::requestShowMyFingerprints, this, &MainWindow::showMyFingerprint);
  // 一期 StatusBar -> 手动下载跳转（openGetNewVersionUrl 函数体保持一期原样，D-2 兜底）。
  // 二期改为分支槽：本次会话有有效 manifest 时弹确认框，否则仍走一期手动跳转。
  connect(m_statusBar, &StatusBar::requestUpdateVersion, this, &MainWindow::onRequestUpdateVersion);
  // 一期 updateFound -> StatusBar 文案链路一字不改（QA P0-6）。
  connect(&m_versionChecker, &VersionChecker::updateFound, m_statusBar, &StatusBar::updateFound);

  // 二期升级链路：manifest 到达 -> 控制器确认 -> 弹确认框；控制器阶段/结果 -> 进度框。
  connect(&m_versionChecker, &VersionChecker::manifestReady, this, &MainWindow::onManifestReady);
  connect(&m_updater, &UpdaterController::confirmRequired, this, &MainWindow::onUpdateConfirmRequired);
  connect(&m_updater, &UpdaterController::stageChanged, this, &MainWindow::onUpdateStage);
  connect(&m_updater, &UpdaterController::succeeded, this, &MainWindow::onUpdateSucceeded);
  connect(&m_updater, &UpdaterController::failed, this, &MainWindow::onUpdateFailed);
  connect(&m_updater, &UpdaterController::requestStopCore, this, [this]() {
    if (m_coreProcess.isStarted())
      m_coreProcess.stop();
  });

  connect(m_guiDupeChecker, &QLocalServer::newConnection, this, &MainWindow::showAndActivate);

  connect(ui->btnEditName, &QPushButton::clicked, this, &MainWindow::showHostNameEditor);

  connect(ui->lineEditName, &QLineEdit::editingFinished, this, &MainWindow::setHostName);

  connect(m_networkMonitor, &NetworkMonitor::ipAddressesChanged, this, &MainWindow::updateIpLabel);
}

void MainWindow::toggleLogVisible(bool visible)
{
  Settings::setValue(Settings::Gui::LogExpanded, visible);
  if (!visible) {
    m_logDock->hide();
  }
  // 窗口尺寸不在这里硬算：交给 applyLogWindowSize 统一处理。
  // 这样「窗口还没显示时切换日志」「快速连点」都不会漏掉一次尺寸校正。
  applyLogWindowSize();
  QTimer::singleShot(0, this, &MainWindow::applyLogWindowSize);
  Settings::setValue(Settings::Gui::WindowGeometry, windowGeometryForSave());
}

void MainWindow::applyLogWindowSize()
{
  // 只有在窗口真正显示、且日志没浮动时才改窗口尺寸
  if (!isVisible() || isMinimized() || m_logDock->isFloating())
    return;
  if (!m_expandedSize.isValid() || m_expandedSize.height() <= 0)
    return;

  const auto avail = QGuiApplication::primaryScreen()->availableGeometry();
  QSize target = m_expandedSize;
  if (m_logDock->isVisible())
    target.setHeight(m_expandedSize.height() + kLogPanelHeight);
  target.setWidth(qMin(target.width(), avail.width() - 4));
  target.setHeight(qMin(target.height(), avail.height() - 4));

  // 展开/收起永远落在这两个尺寸上：开合多少次都是同一结果，不会累积抬高。
  // 注意：这里【不能】用 setFixedSize 锁死窗口——锁死后一旦某次算错，窗口就再也没法
  // 变回来（用户反馈“点几次日志后界面被拉高且无法恢复正常”就是这么来的）。
  // 统一走 min/max 解锁 + resize，让窗口始终保留可调整、可恢复的能力。
  setMinimumSize(ms(980), ms(660));
  setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  resize(target);

  // 变高时别让窗口底部顶到任务栏外面
  if (const int bottom = y() + target.height(); bottom > avail.bottom() + 1) {
    move(x(), qMax(avail.top(), avail.bottom() - target.height() + 1));
  }
}

void MainWindow::showEvent(QShowEvent *event)
{
  QMainWindow::showEvent(event);
  // 从托盘恢复 / 启动首次显示时补一次尺寸校正
  QTimer::singleShot(0, this, &MainWindow::applyLogWindowSize);
}

QRect MainWindow::windowGeometryForSave() const
{
  QRect rect = geometry();
  // 统一收口：只要日志没有浮动，落盘的尺寸一律用「收起基准」。
  // 否则「展开→收进托盘/退出」这条路径会把撑高的高度写进配置，重启后基准就变高了。
  if (m_expandedSize.isValid() && m_expandedSize.height() > 0 && !m_logDock->isFloating())
    rect.setSize(m_expandedSize);
  return rect;
}

void MainWindow::settingsChanged(const QString &key)
{
  if (key == Settings::Log::Level) {
    m_coreProcess.applyLogLevel();
    return;
  }

  if (key == Settings::Core::ComputerName)
    updateComputerName();

  if ((key == Settings::Security::Certificate) || (key == Settings::Security::KeySize) ||
      (key == Settings::Security::TlsEnabled) || (key == Settings::Security::CheckPeers)) {
    if (TlsUtility::isEnabled()) {
      if (!TlsUtility::isCertValid()) {
        qWarning() << tr("invalid certificate, generating a new one");
        TlsUtility::generateCertificate();
      }
      m_fingerprint = {QCryptographicHash::Sha256, TlsUtility::certFingerprint()};
      updateFingerprintButton();
    }
    updateSecurityIcon(m_statusBar->securityIconVisible());
    return;
  }
}

void MainWindow::serverConfigSaving()
{
  m_serverConfig.commit();
}

void MainWindow::trayIconActivated(QSystemTrayIcon::ActivationReason reason)
{
  if (reason != QSystemTrayIcon::Trigger)
    return;
  isVisible() ? hide() : showAndActivate();
}

void MainWindow::coreProcessError(CoreProcess::Error error)
{
  if (error == CoreProcess::Error::AddressMissing) {
    QMessageBox::warning(
        this, tr("地址未填写"), tr("请填写对端电脑的机器名或 IP 地址。")
    );
  } else if (error == CoreProcess::Error::StartFailed) {
    show();
    auto message = tr("核心程序无法启动。\n"
                      "请检查是否有权限运行 %1。")
                       .arg(kCoreBinName);

    if (Settings::value(Settings::Core::CoreMode) == Settings::CoreMode::Server) {
      const auto mode =
          Settings::value(Settings::Server::ExternalConfigFile).toBool() ? tr("读取") : tr("读写");
      message.append(tr("\n另外，请确认该配置文件可被%1：%2")
                         .arg(mode, Settings::serverConfigFile()));
    }
    QMessageBox::warning(this, kAppName, message);
  }
}

void MainWindow::startCore()
{
  // 今日免费额度已用完：拦截启动（VIP 用户不会进入此状态）
  if (m_quotaExceeded) {
    QMessageBox::information(
        this, tr("今日免费额度已用完"),
        tr("您的免费使用时长（每天 1 小时）已用完，无法启动核心服务。\n"
           "额度将在每天 0 点（北京时间）自动重置；长期使用请联系管理员开通年度 VIP。"),
        QMessageBox::Ok
    );
    return;
  }

  // No Mode Set
  if (m_coreProcess.mode() == CoreMode::None) {
    qDebug().noquote() << "skipping core start, no mode set";
    return;
  }

  // Invalid client settings
  if (m_coreProcess.mode() == CoreMode::Client && Settings::value(Settings::Client::RemoteHost).toString().isEmpty()) {
    qDebug().noquote() << "skipping core start, undefined remotehost";
    return;
  }

  // Save current IP state when server starts
  if (m_coreProcess.mode() == CoreMode::Server && Settings::value(Settings::Core::Interface).toString().isEmpty()) {
    m_serverStartIPs = NetworkMonitor::validAddresses();
    m_serverStartSuggestedIP = m_serverStartIPs.isEmpty() ? "" : m_serverStartIPs.first();
  }

  m_actionStartCore->setVisible(false);
  m_actionRestartCore->setVisible(true);
  m_coreProcess.start();
}

void MainWindow::stopCore()
{
  qDebug() << "stopping core process";
  m_coreProcess.stop();
  m_actionStartCore->setVisible(true);
  m_actionRestartCore->setVisible(false);
}

void MainWindow::onToggleCoreClicked()
{
  // 单一真源：按核心进程当前状态分派，不再依赖 button->action 的 connect/disconnect 倒换。
  using enum ProcessState;
  const auto state = m_coreProcess.processState();
  if (state == Started || state == Starting || state == RetryPending) {
    stopCore();
  } else {
    startCore();
  }
}

void MainWindow::setAccount(const QString &email)
{
  m_accountEmail = email.trimmed();
  refreshAccountChipText();
  if (m_accountChip != nullptr)
    m_accountChip->setToolTip(tr("当前登录账号：%1").arg(email));
  // 拉取真实等级与今日额度；未登录时直接不查
  if (!m_accountEmail.isEmpty() && m_usageClient != nullptr)
    m_usageClient->fetchAccountState();
}

void MainWindow::refreshAccountChipText()
{
  if (m_accountChip == nullptr)
    return;
  // 胶囊显示「邮箱 · 剩余时间」；邮箱过长时保留首尾，中间省略
  QString shown = m_accountEmail;
  if (shown.size() > 22) {
    const int head = 11, tail = 9;
    shown = shown.left(head) + QStringLiteral("…") + shown.right(tail);
  }
  QString remain;
  if (m_accountLevel == QStringLiteral("admin") || m_accountLevel == QStringLiteral("vip")) {
    remain = QStringLiteral("无限制");
  } else {
    const int left = qMax(0, m_accountDailyLimit - m_accountTodaySeconds);
    remain = QStringLiteral("剩 %1 分钟").arg(left / 60);
  }
  m_accountChip->setText(shown + QStringLiteral(" · ") + remain);

  if (m_levelChip == nullptr)
    return;
  if (m_accountLevel == QStringLiteral("admin")) {
    m_levelChip->setText(QStringLiteral("管理员"));
    m_levelChip->setStyleSheet(QStringLiteral(
        "QLabel#levelChip { color: #FFD98A; background: rgba(255,190,70,0.16);"
        "  border: 1px solid rgba(255,190,70,0.5); border-radius: 11px;"
        "  padding: 2px 9px; font-size: 13px; font-weight: 700; }"));
  } else if (m_accountLevel == QStringLiteral("vip")) {
    m_levelChip->setText(QStringLiteral("VIP"));
    m_levelChip->setStyleSheet(QStringLiteral(
        "QLabel#levelChip { color: #8FE9FF; background: rgba(60,190,235,0.18);"
        "  border: 1px solid rgba(90,210,245,0.5); border-radius: 11px;"
        "  padding: 2px 9px; font-size: 13px; font-weight: 700; }"));
  } else {
    m_levelChip->setText(QStringLiteral("试用"));
    m_levelChip->setStyleSheet(QStringLiteral(
        "QLabel#levelChip { color: #C8D6E5; background: rgba(150,160,180,0.14);"
        "  border: 1px solid rgba(160,175,195,0.35); border-radius: 11px;"
        "  padding: 2px 9px; font-size: 13px; font-weight: 600; }"));
  }
}

void MainWindow::onAccountStateReady(const QString &level, int dailyLimitSeconds, int todaySeconds)
{
  if (level.isEmpty())
    return; // 查询失败：保留现有显示，不覆盖
  m_accountLevel = level;
  m_accountDailyLimit = dailyLimitSeconds;
  m_accountTodaySeconds = todaySeconds;
  refreshAccountChipText();
}

void MainWindow::logout()
{
  const auto answer = QMessageBox::question(
      this, tr("退出登录"), tr("确定要退出当前账号吗？退出后需要重新登录。"),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No
  );
  if (answer != QMessageBox::Yes)
    return;

  // 1) 停止核心进程，避免登出后核心仍在运行
  if (m_coreProcess.isStarted())
    stopCore();

  // 2) 清除云端会话 token（"保存密码"凭证保留，方便下次预填）
  {
    CloudAuthClient client;
    client.signOut();
  }

  // 3) 重新弹出登录框
  hide();
  AuthDialog authDialog(this);
  if (authDialog.exec() != QDialog::Accepted) {
    // 用户取消登录 → 退出程序
    qApp->quit();
    return;
  }
  setAccount(authDialog.account());
  showAndActivate();
  qInfo() << "user re-authenticated:" << qPrintable(authDialog.account());
}

void MainWindow::onUsageReported(int totalSeconds, bool allowed, bool ok, const QString &message)
{
  if (!ok) {
    // 网络抖动/鉴权失败不拦截正常使用，静默记录，下个心跳重试
    qWarning() << "usage report failed:" << qPrintable(message);
    return;
  }
  m_usageSeconds = totalSeconds;
  // 试用账号的剩余时间随心跳刷新；管理员/VIP 显示「无限制」不受影响
  if (m_accountLevel == QStringLiteral("trial")) {
    m_accountTodaySeconds = totalSeconds;
    refreshAccountChipText();
  }
  if (allowed) {
    m_quotaExceeded = false;
    return;
  }
  // 今日免费额度用尽
  if (!m_quotaExceeded) {
    m_quotaExceeded = true;
    if (m_coreProcess.isStarted())
      stopCore();
    const int mins = m_usageSeconds / 60;
    QMessageBox::information(
        this, tr("今日免费额度已用完"),
        tr("您今日的免费使用时长（1 小时）已用完，核心服务已暂停。\n"
           "本次已用约 %1 分钟。额度将在每天 0 点（北京时间）自动重置。\n\n"
           "如需长期使用，可升级年度 VIP，请联系管理员开通。")
            .arg(mins),
        QMessageBox::Ok
    );
  }
}

void MainWindow::clearSettings()
{
  qDebug() << "clearing settings";

  m_networkMonitor->stopMonitoring();

  disconnect(&m_coreProcess, nullptr, this, nullptr);
  disconnect(&m_versionChecker, nullptr, this, nullptr);
  disconnect(m_guiDupeChecker, nullptr, this, nullptr);
  disconnect(m_trayIcon, nullptr, this, nullptr);
  disconnect(m_logDock->toggleViewAction(), nullptr, this, nullptr);

  m_coreProcess.stop();
  m_coreProcess.clearSettings();

  m_saveOnExit = false;
  diagnostic::clearSettings(true);
}

bool MainWindow::saveServerConfig()
{
  QString fileName = QFileDialog::getSaveFileName(this, tr("保存服务器配置为…"));

  if (!fileName.isEmpty() && !m_serverConfig.save(fileName)) {
    QMessageBox::warning(this, tr("保存失败"), tr("无法把服务器配置写入该文件。"));
    return true;
  }

  return false;
}

void MainWindow::openAboutDialog()
{
  AboutDialog about(this);
  about.exec();
}

void MainWindow::openGetNewVersionUrl() const
{
  QDesktopServices::openUrl(QUrl(kUrlDownload));
}

// ── 二期自动升级链路 ─────────────────────────────────────────────────────
void MainWindow::onRequestUpdateVersion()
{
  // 按钮链路分支（P2 §2.3-3）：本次会话有有效 manifest 走确认弹窗；否则保留一期手动跳转。
  if (m_hasValidManifest) {
    onUpdateConfirmRequired(m_lastManifest);
  } else {
    openGetNewVersionUrl();
  }
}

void MainWindow::onManifestReady(const Manifest &manifest)
{
  // 记录本次会话有效 manifest，供「有新版本」按钮点击分支使用。
  m_lastManifest = manifest;
  m_hasValidManifest = true;

  // 强制升级门槛：manifest 可选字段 minSupportedVersion 非空时，当前版本低于门槛才强制。
  // 语义推导（VersionChecker.cpp:171-176）：compareVersions(left, right) 返回 1 表示 right 更新、
  // -1 表示 right 更旧。代入 left=current / right=minSupported：
  //   compareVersions(current, minSupported) > 0  ⇔  minSupported 比 current 新  ⇔  当前低于门槛。
  // 注意：派单初稿写作 < 0 系笔误（team-lead 已确认），< 0 恰好表示当前已达标，切勿改回。
  const bool tooOld = !manifest.minSupportedVersion.isEmpty() &&
                      VersionChecker::compareVersions(QString::fromUtf8(kVersion), manifest.minSupportedVersion) > 0;
  m_lastManifestMandatory = tooOld;

  // AC-03-2：合法 JSON manifest 解析后状态栏按钮显示「有新版本」+ 悬浮提示。
  // 直接调用 StatusBar 槽（只更新一次文案），不重发 VersionChecker::updateFound 信号，
  // 从而兼顾 §2.4「避免同一新版本弹两次 StatusBar」的意图。
  m_statusBar->updateFound(manifest.version);
  if (tooOld) {
    // 强制模式下状态栏给出明确中文提示；普通模式文案保持原样。
    m_statusBar->showMessage(QStringLiteral("此版本必须升级，升级后才能继续使用本软件"), 0);
    qWarning().noquote() << QStringLiteral("mandatory update required: current %1 below minSupportedVersion %2")
                                .arg(QString::fromUtf8(kVersion), manifest.minSupportedVersion);
  }

  // 四点加固「暂不升级」：生效点在 HTTP 响应之后，对同版本抑制确认弹窗；
  // 强制模式下忽略该抑制（tooOld > skip），即使用户此前跳过也必须弹强制框。
  // 版本检查请求由 VersionChecker::checkLatest() 独立完成，这里不触碰，保证抓包仍有 manifest GET（AC-01-4）。
  if (!tooOld) {
    const QString skippedVersion = Settings::value(Settings::Gui::SkippedVersion).toString();
    if (!skippedVersion.isEmpty() && skippedVersion == manifest.version) {
      qInfo().noquote() << QStringLiteral("update prompt suppressed: version %1 was skipped by user").arg(manifest.version);
      m_statusBar->clearFound(); // 状态栏恢复检查前状态（AC-01-1）
      return;
    }
  }
  // 转给控制器弹确认框（AC-06）。
  m_updater.onManifestReady(manifest);
}

void MainWindow::onUpdateConfirmRequired(const Manifest &manifest)
{
  // 同版本跳过记录对手动「有新版本」入口同样生效（AC-01-2/3）；
  // 强制模式（tooOld）下必须忽略跳过记录，否则「暂不升级」会绕开强制门槛。
  if (!m_lastManifestMandatory) {
    const QString skippedVersion = Settings::value(Settings::Gui::SkippedVersion).toString();
    if (!skippedVersion.isEmpty() && skippedVersion == manifest.version) {
      qInfo().noquote() << QStringLiteral("update confirm skipped for version %1").arg(manifest.version);
      m_statusBar->clearFound();
      return;
    }
  }
  // 只在 Idle/Confirming 允许弹框；下载/校验/解包/交接中忽略重复触发。
  if (!m_updater.canConfirm())
    return;
  m_updater.prepareConfirm(manifest);
  // mandatory 由本次会话的 manifest 门槛判定决定；非强制传 false，保持三按钮既有行为。
  auto *dialog = new UpdateConfirmDialog(manifest, this, m_lastManifestMandatory);
  connect(dialog, &UpdateConfirmDialog::confirmed, this, [this, dialog]() {
    dialog->deleteLater();

    // 展示进度框（下载失败时提供重试/取消）。
    if (!m_updateProgress)
      m_updateProgress = new UpdateProgressDialog(this);
    m_updateProgress->setStage(QStringLiteral("正在下载升级包…"), 5);
    m_updateProgress->show();
    m_updateProgress->raise();
    m_updateProgress->activateWindow();

    // 重试按钮：重新走确认后的下载流程（仍在本次会话、manifest 有效）。
    // 先断开本对象与该进度框的所有连接，避免多次确认后重复触发。
    disconnect(m_updateProgress, nullptr, this, nullptr);
    connect(m_updateProgress, &UpdateProgressDialog::retry, this, [this]() {
      if (m_hasValidManifest) {
        if (m_updateProgress)
          m_updateProgress->setStage(QStringLiteral("正在下载升级包…"), 5);
        // 重试是用户已确认后的下载重试：直接置 Confirming 再确认，不重弹确认框。
        // 必须把本次会话 manifest 补回控制器；失败态 resetFlow() 已清空其内部副本，
        // 否则 confirm() 会用空 packageUrl 启动下载，界面停在 5% 且服务端无新请求。
        m_updater.prepareConfirm(m_lastManifest);
        m_updater.confirm();
      }
    });
    connect(m_updateProgress, &UpdateProgressDialog::cancelled, this, [this]() {
      m_updater.cancel();
      if (m_updateProgress)
        m_updateProgress->hide();
    });
    // 失败态「退出程序」：与确认框 quitRequested 同一走法，走 m_actionQuit 的退出清理流程。
    // 「取消」只取消升级并回到主界面，二者不可混用。
    connect(m_updateProgress, &UpdateProgressDialog::quitRequested, this, [this]() {
      qInfo().noquote() << QStringLiteral("update failure: user chose to exit program");
      if (m_updateProgress)
        m_updateProgress->hide();
      if (m_actionQuit)
        m_actionQuit->trigger();
      else
        QCoreApplication::quit(); // 极端空指针兜底，正常不会走到
    });

    m_updater.confirm();
  });
  connect(dialog, &UpdateConfirmDialog::cancelled, this, [this, dialog]() {
    m_updater.cancel(); // 回到空闲态：未确认零下载零替换（AC-06）
    dialog->deleteLater();
  });
  // 强制模式「退出程序」：走菜单/托盘同一条退出清理链路（立 m_forceQuit 再 close，不会被收进托盘）。
  // 与 cancelled 分开，避免复用信号时被误判为普通取消、或重置升级状态后却没真正退出。
  connect(dialog, &UpdateConfirmDialog::quitRequested, this, [this, dialog]() {
    qInfo().noquote() << QStringLiteral("mandatory update: user chose to exit program");
    dialog->deleteLater();
    if (m_actionQuit)
      m_actionQuit->trigger();
    else
      QCoreApplication::quit(); // 极端空指针兜底，正常不会走到
  });
  connect(dialog, &UpdateConfirmDialog::skipped, this, [this, dialog](const QString &version) {
    // 「暂不升级」立即落盘，供下一次检查/重启后精确比对；不进入 prepareConfirm()。
    Settings::setValue(Settings::Gui::SkippedVersion, version);
    Settings::save();
    m_updater.cancel(); // 未确认零下载：不创建临时目录、不写程序包（AC-01-1）
    m_statusBar->clearFound();
    qInfo().noquote() << QStringLiteral("update deferred for version %1, saved skippedVersion").arg(version);
    dialog->deleteLater();
  });
  dialog->exec();
}

void MainWindow::onUpdateStage(const QString &stage, int percent)
{
  if (m_updateProgress)
    m_updateProgress->setStage(stage, percent);
}

void MainWindow::onUpdateSucceeded(const QString &version)
{
  Q_UNUSED(version)
  qInfo().noquote() << QStringLiteral("update handoff done, helper will replace after exit");
  // 交给 helper 替换；主程序随后退出以释放文件句柄。
  QTimer::singleShot(200, this, [this]() { QCoreApplication::quit(); });
}

void MainWindow::onUpdateFailed(const QString &userMessage)
{
  if (!m_updateProgress)
    m_updateProgress = new UpdateProgressDialog(this);
  // 下载失败可重试（AC-05-4）；其它失败（校验/ZIP/回滚）不可重试。
  // 控制器现已把具体原因拼进文案，改用前缀判定，避免原因文字导致 mismatch。
  const bool retryable = userMessage.startsWith(QStringLiteral("下载失败"));
  m_updateProgress->showFailure(userMessage, retryable);
  m_updateProgress->show();
  m_updateProgress->raise();
}

void MainWindow::openSettings()
{
  auto dialog = SettingsDialog(this, m_serverConfig);

  connect(&dialog, &SettingsDialog::requestRemoveAllSettings, this, &MainWindow::clearSettings, Qt::UniqueConnection);
  if (dialog.exec() == QDialog::Accepted) {
    Settings::save();
    disconnect(&dialog, &SettingsDialog::requestRemoveAllSettings, nullptr, nullptr);

    applyConfig();

    if (m_coreProcess.isStarted()) {
      m_coreProcess.restart();
    }
  }
}

void MainWindow::resetCore()
{
  m_coreProcess.restart();
}

void MainWindow::showMyFingerprint()
{
  FingerprintDialog fingerprintDialog(this, m_fingerprint);
  fingerprintDialog.exec();
}

void MainWindow::coreModeToggled(bool checked)
{
  // this method is called when rbClient or rbServer toggles
  // with both being in the same group one must be turned on if the other is turned off
  // only react to toggle on to avoid calling everything twice when the user switches modes
  if (!checked)
    return;

  Settings::CoreMode mode = Settings::CoreMode::None;

  if (ui->rbModeServer->isChecked())
    mode = Settings::CoreMode::Server;
  if (ui->rbModeClient->isChecked())
    mode = Settings::CoreMode::Client;

  qDebug() << QStringLiteral("change mode to: %1").arg(QVariant::fromValue(mode).toString());

  if (m_coreProcess.isStarted() && m_coreProcess.mode() != mode)
    m_coreProcess.stop();
  m_coreProcess.setMode(mode);

  Settings::setValue(Settings::Core::CoreMode, mode);
  Settings::save();

  updateModeControls();
}

void MainWindow::updateModeControls()
{
  const auto mode = m_coreProcess.mode();
  const bool isServer = mode == Settings::CoreMode::Server;
  const bool isClient = mode == Settings::CoreMode::Client;

  ui->serverOptions->setVisible(isServer);
  ui->clientOptions->setVisible(isClient);
  ui->lblNoMode->setVisible(!isServer && !isClient);
  toggleCanRunCore(canRunCore());

  ui->lblIpAddresses->setVisible(
      (isClient && !Settings::value(Settings::Core::Interface).toString().isEmpty()) || isServer
  );

  if (ui->lblIpAddresses->isVisible())
    updateNetworkInfo();

  if (isServer) {
    m_networkMonitor->startMonitoring();
  } else {
    m_networkMonitor->stopMonitoring();
  }

  if (isServer || isClient)
    updateModeControlLabels();
}

void MainWindow::updateModeControlLabels()
{
  const bool isServer = m_coreProcess.mode() == CoreMode::Server;
  const bool isStarted = m_coreProcess.isStarted();

  QString startText;
  QString stopText;
  QIcon startIcon;
  QIcon stopIcon;

  // 七谷智能是中文发行版：这几个按钮文案曾走 tr()，但发布包里翻译器未生效时会
  // 回退成英文（用户看到 Connect/Disconnect）。直接写中文源文案，保证不受
  // 翻译文件加载状态影响；菜单里的同名动作在 retranslateUi() 中已经是中文。
  if (isServer) {
    startText = QStringLiteral("启动");
    stopText = QStringLiteral("停止");
    startIcon = QIcon::fromTheme(QStringLiteral("system-run"));
    stopIcon = QIcon::fromTheme(QIcon::ThemeIcon::ProcessStop);
  } else {
    startText = QStringLiteral("连接");
    stopText = QStringLiteral("断开");
    startIcon = QIcon::fromTheme(QStringLiteral("network-connect"));
    stopIcon = QIcon::fromTheme(QStringLiteral("network-disconnect"));
  }

  m_actionStartCore->setText(startText);
  m_actionStartCore->setIcon(startIcon);
  m_actionStopCore->setText(stopText);
  m_actionStopCore->setIcon(stopIcon);

  if (isStarted) {
    ui->btnToggleCore->setText(stopText);
    ui->btnToggleCore->setIcon(stopIcon);
  } else {
    ui->btnToggleCore->setText(startText);
    ui->btnToggleCore->setIcon(startIcon);
  }
}

void MainWindow::updateSecurityIcon(bool visible)
{
  m_statusBar->setSecurityIconVisible(visible);
  if (!visible)
    return;
  m_statusBar->setSecurityIcon(TlsUtility::isEnabled());
}

void MainWindow::updateNetworkInfo()
{
  const auto mode = m_coreProcess.mode();
  if (mode == CoreMode::None) {
    return;
  }

  if (mode == CoreMode::Server)
    updateIpLabel(NetworkMonitor::validAddresses());
  else
    updateIpLabel({Settings::value(Settings::Core::Interface).toString()});
}

void MainWindow::serverConnectionConfigureClient(const QString &clientName)
{
  m_serverConfigDialogVisible = true;
  ServerConfigDialog dialog(this, m_serverConfig);
  if (dialog.addClient(clientName) && dialog.exec() == QDialog::Accepted) {
    m_coreProcess.restart();
  }
  m_serverConfigDialogVisible = false;
}

//////////////////////////////////////////////////////////////////////////////
// End slots
//////////////////////////////////////////////////////////////////////////////

void MainWindow::open()
{
  if (!Settings::value(Settings::Gui::Autohide).toBool())
    showAndActivate();
  else if (deskflow::platform::isMac())
    // macOS to call hide after this function ends
    QTimer::singleShot(1, this, &MainWindow::hide);
  else
    hide();

  // if a critical error was shown just before the main window (i.e. on app
  // load), it will be hidden behind the main window. therefore we need to raise
  // it up in front of the main window.
  // HACK: because the `onShown` event happens just as the window is shown, the
  // message box has a chance of being raised under the main window. to solve
  // this we delay the error dialog raise by a split second. this seems a bit
  // hacky and fragile, so maybe there's a better approach.
  const auto kCriticalDialogDelay = 100;
  QTimer::singleShot(kCriticalDialogDelay, this, &messages::raiseCriticalDialog);

  // 二期 autoupdate：启动后单次触发版本检查（不轮询）。条件门：URL 非空 && 开关为 true。
  // 默认 kUrlUpdateCheck 为空串 -> 零请求（AC-02-3 / AC-11-4，一期 fail-safe 不冲突）。
  // 延迟避开启动期 core 创建竞争。
  {
    const QString url = Settings::value(Settings::Gui::UpdateCheckUrl).toString();
    const bool enabled = Settings::value(Settings::Gui::AutoUpdateCheck).toBool();
    if (!url.isEmpty() && enabled) {
      constexpr int kUpdateCheckDelayMs = 1500;
      QTimer::singleShot(kUpdateCheckDelayMs, this, [this]() { m_versionChecker.checkLatest(); });
    } else {
      // 保留 AC-02 对照组日志：URL 空或开关关闭时零请求。
      qDebug("version check is disabled, no url configured");
    }
  }

  // 读取上次 helper 替换结果并展示（AC-09-5：升级失败已回滚）。
  {
    QString resultVersion;
    QString resultReason;
    QString resultError;
    if (PendingState::readResult(&resultVersion, &resultReason, &resultError)) {
      if (resultReason.isEmpty()) {
        qInfo().noquote() << QStringLiteral("已升级到 v%1").arg(resultVersion);

        // ── 四点加固「卡旧版」检测（AC-06/07）──────────────────────────
        // 只在成功结果上判定；解析失败 / 版本一致 / 已提示过均静默。
        const QString currentVersion = QString::fromUtf8(kVersion);
        if (!isValidFourPartVersion(resultVersion)) {
          qWarning().noquote() << QStringLiteral("update-state invalid resultVersion parse, stale check skipped: %1")
                                      .arg(resultVersion);
        } else if (resultVersion == currentVersion) {
          qInfo().noquote() << QStringLiteral("stale version check: recorded %1 equals current %2, silent")
                                   .arg(resultVersion, currentVersion);
        } else if (VersionChecker::compareVersions(resultVersion, currentVersion) < 0) {
          // 记录的目标版本比当前运行版本新 = 卡旧版。
          const QString notified = Settings::value(Settings::Gui::StaleVersionNotified).toString();
          if (notified == resultVersion) {
            qInfo().noquote() << QStringLiteral("stale version %1 already notified, silent").arg(resultVersion);
          } else {
            qWarning().noquote() << QStringLiteral("stale version detected: current %1, recorded %2")
                                        .arg(currentVersion, resultVersion);
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(QStringLiteral("升级状态排查"));
            // 三段文字：当前版本 / 记录版本 / 排查动作；不展示机器名、IP 或具体路径。
            box.setText(
                QStringLiteral(
                    "<p><b>当前版本：</b>%1</p>"
                    "<p><b>记录版本：</b>%2</p>"
                    "<p><b>排查指引：</b>记录显示本机应已升级到更高版本，但当前仍在运行旧版本。"
                    "请确认 helper 替换日志，重新执行升级或手动安装记录版本；必要时联系管理员。</p>")
                    .arg(currentVersion, resultVersion)
            );
            box.setStyleSheet(darkMessageBoxStyle());
            // AC-06-1：单一确认按钮，逐字为「知道了」。
            box.addButton(QStringLiteral("知道了"), QMessageBox::AcceptRole);
            box.exec();
            Settings::setValue(Settings::Gui::StaleVersionNotified, resultVersion);
            Settings::save();
          }
        } else {
          qInfo().noquote() << QStringLiteral("stale version check: recorded %1 is not newer than current %2, silent")
                                   .arg(resultVersion, currentVersion);
        }
      } else {
        // AC-09-5：界面显示「升级失败，已回滚到原版本」。
        qWarning().noquote() << QStringLiteral("升级失败，已回滚到原版本");
        QMessageBox::warning(this, QStringLiteral("升级结果"), QStringLiteral("升级失败，已回滚到原版本"));
      }
      PendingState::clearResult(); // 只提示一次
    } else {
      // 文件缺失 / JSON 损坏 / 无结果字段：只记日志，绝不弹卡旧版指引（AC-07-2）。
      qDebug().noquote() << QStringLiteral("update-state has no usable result, stale check skipped: %1")
                                .arg(resultError.isEmpty() ? QStringLiteral("unknown") : resultError);
    }
  }

  if (Settings::value(Settings::Gui::AutoStartCore).toBool()) {
    startCore();
  } else {
    // 不随 GUI 自启核心时，也要主动探一次：如果上次退出后核心还活着，
    // 立刻接管它，避免界面显示“启动”却断不开一个正在运行的核心。
    m_coreProcess.checkExistingProcess();
  }
}

void MainWindow::createMenuBar()
{
  m_menuFile->addAction(m_actionStartCore);
  m_menuFile->addAction(m_actionRestartCore);
  m_menuFile->addAction(m_actionStopCore);
  m_menuFile->addSeparator();
  m_menuFile->addAction(m_actionSendFile);

#ifdef Q_OS_WIN
  auto *actionEdgeDrop = new QAction(tr("拖到屏幕边缘即发送"), this);
  actionEdgeDrop->setCheckable(true);
  actionEdgeDrop->setChecked(
      Settings::value(QStringLiteral("gui/edgeDrop")).isValid() ? Settings::value(QStringLiteral("gui/edgeDrop")).toBool()
                                                               : true
  );
  connect(actionEdgeDrop, &QAction::toggled, this, [this, actionEdgeDrop](bool on) {
    Settings::setValue(QStringLiteral("gui/edgeDrop"), on);
    if (on) {
      setupEdgeDrop();
      m_logDock->appendLine(tr("[文件] 已开启「拖到屏幕边缘即发送」"));
    } else {
      if (m_edgeTimer) {
        m_edgeTimer->stop();
        m_edgeTimer->deleteLater();
        m_edgeTimer = nullptr;
      }
      m_dragHeld = false;
      m_dragArmed = false;
      m_dragDone = false;
      m_dragPaths.clear();
      if (m_edgeStrip) {
        m_edgeStrip->dismiss();
        m_edgeStrip->setParent(nullptr);
        m_edgeStrip->deleteLater();
        m_edgeStrip = nullptr;
      }
      m_logDock->appendLine(tr("[文件] 已关闭「拖到屏幕边缘即发送」"));
    }
    actionEdgeDrop->setText(on ? tr("拖到屏幕边缘即发送（已开启）") : tr("拖到屏幕边缘即发送（已关闭）"));
  });
  m_menuFile->addAction(actionEdgeDrop);
#endif

  m_menuFile->addSeparator();
  m_menuFile->addAction(m_actionQuit);

  m_menuEdit->addAction(m_actionSettings);

  m_menuView->addAction(m_logDock->toggleViewAction());

  m_menuHelp->addAction(m_actionShowHelp);

  // 手动检查更新入口：直接走 VersionChecker 的 manifest 检查链（与启动自动检查同一套逻辑）。
  auto *actionCheckUpdate = new QAction(tr("检查更新"), this);
  actionCheckUpdate->setMenuRole(QAction::NoRole);
  connect(actionCheckUpdate, &QAction::triggered, this, [this]() {
    qInfo("manual update check requested from Help menu");
    m_statusBar->showMessage(tr("正在检查更新…"), 5000);
    m_versionChecker.checkLatest();
  });
  m_menuHelp->addAction(actionCheckUpdate);

  auto menuBar = new QMenuBar(this);
  menuBar->addMenu(m_menuFile);
  menuBar->addMenu(m_menuEdit);
  menuBar->addMenu(m_menuView);
  menuBar->addMenu(m_menuHelp);

  setMenuBar(menuBar);
}

void MainWindow::setupTrayIcon()
{
  auto trayMenu = new QMenu(this);
  trayMenu->addActions(
      {m_actionStartCore, m_actionRestartCore, m_actionStopCore, m_actionMinimize, m_actionRestore, m_actionTrayQuit}
  );
  trayMenu->insertSeparator(m_actionMinimize);
  trayMenu->insertSeparator(m_actionTrayQuit);
  m_trayIcon->setContextMenu(trayMenu);

  setTrayIcon();

  // Never hand Windows an empty HICON: the shell tray callback would then read
  // freed memory and kill the process.
  if (m_trayIcon->icon().isNull()) {
    const auto fallback = QIcon(QStringLiteral(":/icons/deskflow-dark/apps/64/org.deskflow.deskflow-symbolic.svg"));
    if (!fallback.isNull()) {
      m_trayIcon->setIcon(fallback);
    } else {
      QPixmap solid(32, 32);
      solid.fill(QColor(31, 61, 122));
      m_trayIcon->setIcon(QIcon(solid));
    }
  }

  m_trayIcon->setToolTip(QStringLiteral("%1  %2").arg(kAppName, kBrandVersion));
  m_trayIcon->show();
}

void MainWindow::applyConfig()
{
  // 版本号始终显示在窗口标题（用户要求：每做一个版本都要能在 logo 旁边看到版本）
  setWindowTitle(QStringLiteral("%1  %2").arg(kAppName, kBrandVersion));

  const auto host = Settings::value(Settings::Client::RemoteHost).toString();
  QSignalBlocker hostnameBlocker(ui->cbHostname);
  ui->cbHostname->clear();
  ui->cbHostname->addItems(Settings::value(Settings::Client::RecentRemoteHosts).toStringList());
  if (!host.isEmpty())
    ui->cbHostname->setCurrentText(host);

  updateFingerprintButton();
  setTrayIcon();

  if (const auto ip = Settings::value(Settings::Core::Interface).toString(); !ip.isEmpty()) {
    m_serverStartIPs = {ip};
    m_serverStartSuggestedIP = ip;
  }

  coreModeToggled(true);
}

void MainWindow::saveSettings() const
{
  if (ui->rbModeClient->isChecked()) {
    Settings::setValue(Settings::Core::CoreMode, Settings::CoreMode::Client);
  } else if (ui->rbModeServer->isChecked()) {
    Settings::setValue(Settings::Core::CoreMode, Settings::CoreMode::Server);
  }
  if (!ui->cbHostname->currentText().isEmpty()) {
    Settings::setValue(Settings::Client::RemoteHost, ui->cbHostname->currentText());
  }
  Settings::save();
}

void MainWindow::setTrayIcon()
{
  if (m_trayIcon == nullptr || !m_trayIcon->isVisible())
    return;

  // The qrc keys carry the .svg suffix, so the path must as well. Without the
  // suffix the load fails silently, Windows gets an empty HICON and the tray
  // callback dereferences freed memory (crash inside DWrite/QTextEngine).
  static const auto fallbackPath = QStringLiteral(":/icons/%1-%2/apps/64/%3.svg");
  static const auto legacyPath = QStringLiteral(":/icons/%1-%2/apps/64/org.deskflow.deskflow%3.svg");

  const auto loadTrayIcon = [](const QString &branded, const QString &legacy) -> QIcon {
    auto icon = QIcon(branded);
    if (icon.isNull())
      icon = QIcon(legacy);
    return icon;
  };

  QString themeIcon = kRevFqdnName;
  if (!Settings::value(Settings::Gui::SymbolicTrayIcon).toBool()) {
    if (deskflow::platform::isMac()) {
      if (const auto icon = QIcon::fromTheme(themeIcon); !icon.isNull())
        m_trayIcon->setIcon(icon);
    } else {
      if (const auto icon = loadTrayIcon(
              fallbackPath.arg(kAppId, QStringLiteral("dark"), themeIcon),
              legacyPath.arg(kAppId, QStringLiteral("dark"), QString())
          );
          !icon.isNull()) {
        m_trayIcon->setIcon(icon);
      }
    }
    return;
  }

  themeIcon.append(QStringLiteral("-symbolic"));

  if (deskflow::platform::isWindows()) {
    QSettings settings(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
        QSettings::NativeFormat
    );
    const QString theme = settings.value(QStringLiteral("SystemUsesLightTheme"), 1).toBool() ? QStringLiteral("light")
                                                                                             : QStringLiteral("dark");
    if (const auto icon = loadTrayIcon(
            fallbackPath.arg(kAppId, theme, themeIcon),
            legacyPath.arg(kAppId, theme, QStringLiteral("-symbolic"))
        );
        !icon.isNull()) {
      m_trayIcon->setIcon(icon);
    } else {
      qWarning() << "tray icon resource missing, keeping the previous icon";
    }
    return;
  }

  auto icon = QIcon::fromTheme(themeIcon);
  if (icon.isNull())
    icon = loadTrayIcon(fallbackPath.arg(kAppId, iconMode(), themeIcon), legacyPath.arg(kAppId, iconMode(), QStringLiteral("-symbolic")));
  if (icon.isNull()) {
    qWarning() << "tray icon resource missing, keeping the previous icon";
    return;
  }
  icon.setIsMask(true);
  m_trayIcon->setIcon(icon);
}

void MainWindow::handleLogLine(const QString &line)
{
  m_logDock->appendLine(line);

  // 服务器模式下从 core 日志里记住最近一个客户端 IP，供文件直传使用
  if (m_coreProcess.mode() == CoreMode::Server) {
    static const QRegularExpression ipPattern(QStringLiteral("\\b(\\d{1,3}(?:\\.\\d{1,3}){3})\\b"));
    auto it = ipPattern.globalMatch(line);
    while (it.hasNext()) {
      const auto ip = it.next().captured(1);
      if (ip.startsWith(QStringLiteral("0.")) || ip.startsWith(QStringLiteral("127.")))
        continue;
      if (ip == m_currentIpAddress)
        continue;
      m_lastServerClientIp = ip;
    }
  }
}

namespace {
int svEndpointPort(const QString &endpoint)
{
  const int index = endpoint.lastIndexOf(QLatin1Char(':'));
  if (index < 0)
    return -1;
  return endpoint.mid(index + 1).toInt();
}

QString svEndpointHost(const QString &endpoint)
{
  const int index = endpoint.lastIndexOf(QLatin1Char(':'));
  if (index < 0)
    return endpoint;
  QString host = endpoint.left(index);
  if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']')))
    host = host.mid(1, host.size() - 2);
  return host;
}

bool svUsablePeer(const QString &ip, const QString &selfIp)
{
  if (ip.isEmpty())
    return false;
  if (ip == QLatin1String("127.0.0.1") || ip == QLatin1String("::1") || ip == QLatin1String("0.0.0.0"))
    return false;
  if (ip.startsWith(QLatin1String("0.")) || ip.startsWith(QLatin1String("::")))
    return false;
  if (!selfIp.isEmpty() && ip == selfIp)
    return false;
  return true;
}
} // namespace

QString MainWindow::detectPeerIpFromCore()
{
#ifdef Q_OS_WIN
  const int port = Settings::value(Settings::Core::Port).toInt();
  if (port <= 0)
    return QString();

  QProcess process;
  process.start(QStringLiteral("netstat"), {QStringLiteral("-ano")});
  if (!process.waitForFinished(4000)) {
    process.kill();
    return QString();
  }
  const QString output = QString::fromLocal8Bit(process.readAllStandardOutput());

  QString found;
  const auto lines = output.split(QLatin1Char('\n'));
  for (const auto &raw : lines) {
    const auto line = raw.trimmed();
    if (!line.startsWith(QLatin1String("TCP"), Qt::CaseInsensitive))
      continue;
    if (!line.contains(QLatin1String("ESTABLISHED")))
      continue;
    const auto tokens = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (tokens.size() < 3)
      continue;
    const bool localIsCore = svEndpointPort(tokens.at(1)) == port;
    const bool remoteIsCore = svEndpointPort(tokens.at(2)) == port;
    if (!localIsCore && !remoteIsCore)
      continue;
    const QString peer = localIsCore ? svEndpointHost(tokens.at(2)) : svEndpointHost(tokens.at(1));
    if (svUsablePeer(peer, m_currentIpAddress))
      found = peer;
  }
  return found;
#else
  return QString();
#endif
}

void MainWindow::setupDiscovery()
{
  const bool enabled = Settings::value(QStringLiteral("gui/lanDiscovery")).isValid()
                           ? Settings::value(QStringLiteral("gui/lanDiscovery")).toBool()
                           : true;

  m_discovery = new LanDiscovery(this);
  m_discovery->setEnabled(enabled);
  // 只有服务器模式才回应别人的探测
  m_discovery->setResponderCheck([this] { return m_coreProcess.mode() == CoreMode::Server; });
  m_discovery->start();
  connect(m_discovery, &LanDiscovery::probeFinished, this, [this](const QStringList &ips, const QStringList &names) {
    onDiscoveryFinished(ips, names);
  });

  if (ui && ui->horizontalLayout_3) {
    m_cbDiscovery = new QCheckBox(tr("自动探测"), this);
    m_cbDiscovery->setToolTip(tr("开启后会自动在局域网里寻找服务器，不需要手动填 IP"));
    m_cbDiscovery->setChecked(enabled);
    // 深色底上默认是黑字，几乎看不见，这里显式提亮
    m_cbDiscovery->setStyleSheet(QStringLiteral("color:#DCEBF7;"));
    ui->horizontalLayout_3->addWidget(m_cbDiscovery);

    auto *btnProbe = new QPushButton(tr("探测"), this);
    btnProbe->setObjectName(QStringLiteral("ghostBtn"));
    btnProbe->setCursor(Qt::PointingHandCursor);
    btnProbe->setToolTip(tr("立即在局域网里重新寻找一次服务器"));
    ui->horizontalLayout_3->addWidget(btnProbe);
    connect(btnProbe, &QPushButton::clicked, this, [this] {
      if (m_logDock)
        m_logDock->appendLine(tr("[发现] 手动探测中…"));
      // 开关没开就先打开（打开时本身会探一次），开着就直接再探一次
      if (m_cbDiscovery != nullptr && !m_cbDiscovery->isChecked())
        m_cbDiscovery->setChecked(true);
      else
        runDiscovery();
    });

    connect(m_cbDiscovery, &QCheckBox::toggled, this, [this](bool on) {
      Settings::setValue(QStringLiteral("gui/lanDiscovery"), on);
      m_discovery->setEnabled(on);
      m_logDock->appendLine(on ? tr("[发现] 已开启局域网自动探测") : tr("[发现] 已关闭局域网自动探测"));
      if (on)
        runDiscovery();
    });
  }

  // 启动后如果处于客户端模式且还没填服务器，自动找一次
  QTimer::singleShot(1500, this, [this] {
    if (m_coreProcess.mode() != CoreMode::Client)
      return;
    if (ui && !ui->cbHostname->currentText().trimmed().isEmpty())
      return;
    runDiscovery();
  });
}


namespace dash {
const QColor kAccent(0x38, 0xD9, 0xF0);

/** 整页背景：深蓝渐变 + 三团星云 + 固定种子星点，全部手绘，不依赖图片资源 */
class StarPage : public QWidget
{
public:
  explicit StarPage(QWidget *parent = nullptr) : QWidget(parent)
  {
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = rect();

    QLinearGradient bg(r.topLeft(), r.bottomRight());
    bg.setColorAt(0.0, QColor(0x0C, 0x1A, 0x30));
    bg.setColorAt(0.55, QColor(0x08, 0x12, 0x22));
    bg.setColorAt(1.0, QColor(0x05, 0x0B, 0x16));
    p.fillRect(r, bg);

    struct Neb
    {
      double x, y, rad;
      QColor c;
    };
    const Neb neb[] = {
        {0.10, 0.02, 0.62, QColor(0x1D, 0x4C, 0x86)},
        {0.95, 0.08, 0.50, QColor(0x16, 0x3A, 0x66)},
        {0.40, 1.05, 0.65, QColor(0x10, 0x2E, 0x52)},
    };
    for (const auto &n : neb) {
      QRadialGradient g(QPointF(r.width() * n.x, r.height() * n.y), r.width() * n.rad);
      QColor c = n.c;
      c.setAlpha(58);
      g.setColorAt(0.0, c);
      c.setAlpha(0);
      g.setColorAt(1.0, c);
      p.fillRect(r, g);
    }

    quint32 seed = 20260701u;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 240; ++i) {
      seed = seed * 1664525u + 1013904223u;
      const double x = ((seed >> 8) & 0xFFFF) / 65535.0 * r.width();
      seed = seed * 1664525u + 1013904223u;
      const double y = ((seed >> 8) & 0xFFFF) / 65535.0 * r.height();
      seed = seed * 1664525u + 1013904223u;
      const int t = int((seed >> 16) & 0xF);
      const double rad = 0.5 + t / 9.0;
      QColor c(0xCF, 0xE6, 0xFF);
      c.setAlpha(36 + t * 12);
      p.setBrush(c);
      p.drawEllipse(QPointF(x, y), rad, rad);
    }

    // 电路走线纹理：每两个点是一段，左侧点只和左侧点配对，避免跨屏拉长线
    const QPointF q[] = {
        // 左半区
        {0.02, 0.18}, {0.12, 0.12}, {0.12, 0.30}, {0.03, 0.38}, {0.15, 0.46},
        {0.02, 0.60}, {0.10, 0.66}, {0.04, 0.80}, {0.14, 0.86}, {0.13, 0.99},
        // 右半区
        {0.88, 0.20}, {0.97, 0.14}, {0.90, 0.34}, {0.98, 0.42}, {0.86, 0.56},
        {0.96, 0.62}, {0.90, 0.78}, {0.99, 0.84}, {0.88, 0.92}, {0.96, 0.96},
    };
    QPainterPath circuit;
    for (int i = 0; i + 1 < int(sizeof(q) / sizeof(q[0])); i += 2) {
      const QPointF a(q[i].x() * r.width(), q[i].y() * r.height());
      const QPointF b(q[i + 1].x() * r.width(), q[i + 1].y() * r.height());
      circuit.moveTo(a);
      const double mx = (a.x() + b.x()) / 2.0;
      circuit.lineTo(QPointF(mx, a.y()));
      circuit.lineTo(QPointF(mx, b.y()));
      circuit.lineTo(b);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x2F, 0x8F, 0xAE, 16), 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(circuit);
    p.setPen(QPen(QColor(0x54, 0xC6, 0xE0, 28), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(circuit);

    // 走线端点的焊点
    p.setPen(Qt::NoPen);
    for (int i = 0; i < int(sizeof(q) / sizeof(q[0])); ++i) {
      const QPointF pt(q[i].x() * r.width(), q[i].y() * r.height());
      QColor dot(0x6F, 0xD8, 0xEE);
      dot.setAlpha(42);
      p.setBrush(dot);
      p.drawEllipse(pt, 2.0, 2.0);
    }
  }
};

/** 自绘标题栏：左侧山形 Logo，右侧由调用方塞进按钮 */
class TitleBar : public QWidget
{
public:
  explicit TitleBar(QWidget *parent = nullptr) : QWidget(parent)
  {
    setFixedHeight(56);
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = rect();

    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, QColor(0x0E, 0x1F, 0x37));
    g.setColorAt(1, QColor(0x0A, 0x16, 0x27));
    p.fillRect(r, g);

    const QPointF c(36, r.height() / 2.0);
    p.setPen(Qt::NoPen);
    QRadialGradient halo(c, 24);
    halo.setColorAt(0, QColor(0x38, 0xD9, 0xF0, 80));
    halo.setColorAt(1, QColor(0x38, 0xD9, 0xF0, 0));
    p.setBrush(halo);
    p.drawEllipse(c, 24, 24);

    QPainterPath m1;
    m1.moveTo(c.x() - 16, c.y() + 9);
    m1.lineTo(c.x() - 4, c.y() - 13);
    m1.lineTo(c.x() + 7, c.y() + 9);
    m1.closeSubpath();
    QLinearGradient lg(QPointF(c.x() - 16, c.y() + 9), QPointF(c.x() + 7, c.y() - 13));
    lg.setColorAt(0, QColor(0x2F, 0xD8, 0xC5));
    lg.setColorAt(1, QColor(0x9D, 0xF7, 0xFF));
    p.setBrush(lg);
    p.drawPath(m1);

    QPainterPath m2;
    m2.moveTo(c.x() - 1, c.y() + 9);
    m2.lineTo(c.x() + 8, c.y() - 5);
    m2.lineTo(c.x() + 17, c.y() + 9);
    m2.closeSubpath();
    p.setBrush(QColor(0x3D, 0xB8, 0xE8));
    p.drawPath(m2);

    p.setPen(QPen(QColor(0x38, 0xD9, 0xF0, 60), 1));
    p.drawLine(QPointF(0, r.bottom() - 0.5), QPointF(r.right(), r.bottom() - 0.5));
  }

  void mousePressEvent(QMouseEvent *e) override
  {
    if (e->button() != Qt::LeftButton)
      return;
    if (auto *w = window()->windowHandle())
      w->startSystemMove();
  }

  void mouseDoubleClickEvent(QMouseEvent *e) override
  {
    if (e->button() != Qt::LeftButton)
      return;
    if (window()->isMaximized())
      window()->showNormal();
    else
      window()->showMaximized();
  }
};

/** 两台机器之间的发光连线 + 延迟胶囊（胶囊由调用方放进来） */
class LinkArc : public QWidget
{
public:
  explicit LinkArc(QWidget *parent = nullptr) : QWidget(parent)
  {
    setFixedWidth(156);
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = rect();
    const double cy = r.height() * 0.5;

    QPainterPath path;
    path.moveTo(8, cy + 8);
    path.cubicTo(r.width() * 0.33, cy - 30, r.width() * 0.67, cy - 30, r.width() - 8, cy + 8);

    for (int i = 3; i >= 1; --i) {
      QColor c = kAccent;
      c.setAlpha(16 * i + 8);
      p.setPen(QPen(c, 2.0 * i + 4));
      p.drawPath(path);
    }

    QLinearGradient lg(0, cy - 30, r.width(), cy + 8);
    lg.setColorAt(0.0, QColor(0x2F, 0xD8, 0xC5, 130));
    lg.setColorAt(0.5, QColor(0xAF, 0xF8, 0xFF));
    lg.setColorAt(1.0, QColor(0x2F, 0xD8, 0xC5, 130));
    p.setPen(QPen(QBrush(lg), 2.4));
    p.drawPath(path);

    p.setPen(Qt::NoPen);
    const QPointF ends[2] = {path.pointAtPercent(0.0), path.pointAtPercent(1.0)};
    for (const auto &pt : ends) {
      QRadialGradient g(pt, 10);
      g.setColorAt(0, QColor(0xE8, 0xFF, 0xFF, 210));
      g.setColorAt(1, QColor(0x38, 0xD9, 0xF0, 0));
      p.setBrush(g);
      p.drawEllipse(pt, 10, 10);
    }
  }
};

/** 机器插画：服务器（顶部青色光环）/ 笔记本（雪山壁纸），纯手绘 */
/** 卡片 hover 时把外发光点亮：鼠标进入提亮，离开复原。
    进入子控件也会收到 Leave，所以延后一拍再判断指针是否真的在卡片外。 */
class CardHoverGlow : public QObject
{
public:
  CardHoverGlow(QGraphicsDropShadowEffect *fx, const QColor &idle, const QColor &hot, int idleBlur,
                int hotBlur, QObject *parent = nullptr)
    : QObject(parent), m_fx(fx), m_idle(idle), m_hot(hot), m_idleBlur(idleBlur), m_hotBlur(hotBlur)
  {
  }

protected:
  bool eventFilter(QObject *o, QEvent *e) override
  {
    if (!m_fx)
      return false;
    if (e->type() == QEvent::Enter || e->type() == QEvent::HoverEnter) {
      m_fx->setColor(m_hot);
      m_fx->setBlurRadius(m_hotBlur);
    } else if (e->type() == QEvent::Leave || e->type() == QEvent::HoverLeave) {
      auto *w = qobject_cast<QWidget *>(o);
      if (!w)
        return false;
      QTimer::singleShot(0, w, [this, w] {
        if (!w->rect().contains(w->mapFromGlobal(QCursor::pos()))) {
          m_fx->setColor(m_idle);
          m_fx->setBlurRadius(m_idleBlur);
        }
      });
    }
    return false;
  }

private:
  QGraphicsDropShadowEffect *m_fx;
  QColor m_idle;
  QColor m_hot;
  int m_idleBlur;
  int m_hotBlur;
};

class NodeArt : public QWidget
{
public:
  enum Kind { Server, Laptop };
  explicit NodeArt(Kind kind, QWidget *parent = nullptr) : QWidget(parent), m_kind(kind)
  {
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = rect();
    const double cx = r.center().x();
    // 服务器上方有光环，整体下沉 2px，保证光环和底座都在控件内
    const double cy = r.center().y() + (m_kind == Server ? 6 : 4);

    // 插画按控件尺寸等比缩放：机箱/光环/底座不会被裁到控件外压住下方系统标签
    const double baseW = 92.0;
    const double baseH = 88.0;
    const double sc = qMin(1.0, qMin(r.width() / baseW, r.height() / baseH));
    if (sc < 1.0) {
      p.translate(r.center());
      p.scale(sc, sc);
      p.translate(-r.center());
    }

    QRadialGradient glow(QPointF(cx, r.height() * 0.86), r.width() * 0.44);
    glow.setColorAt(0, QColor(0x2F, 0xD8, 0xC5, 70));
    glow.setColorAt(1, QColor(0x2F, 0xD8, 0xC5, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(QPointF(cx, r.height() * 0.86), r.width() * 0.44, r.height() * 0.14);

    if (m_kind == Server) {
      // 等距立体机箱：顶面 / 左面 / 右面三块，靠明暗差撑出体积
      const double hw = 33; // 半宽
      const double th = 14; // 顶面高
      const double bh = 40; // 箱体高
      const QPointF t(cx, cy - 34);
      const QPointF rgt(cx + hw, cy - 34 + th);
      const QPointF lft(cx - hw, cy - 34 + th);
      const QPointF mid(cx, cy - 34 + th * 2);

      QPainterPath topFace;
      topFace.moveTo(t);
      topFace.lineTo(rgt);
      topFace.lineTo(mid);
      topFace.lineTo(lft);
      topFace.closeSubpath();
      QLinearGradient tg(t, mid);
      tg.setColorAt(0, QColor(0x3A, 0x76, 0x9C));
      tg.setColorAt(1, QColor(0x1D, 0x44, 0x62));
      p.setPen(QPen(QColor(0x54, 0x9A, 0xC2, 150), 1));
      p.setBrush(tg);
      p.drawPath(topFace);

      QPainterPath leftFace;
      leftFace.moveTo(lft);
      leftFace.lineTo(mid);
      leftFace.lineTo(mid + QPointF(0, bh));
      leftFace.lineTo(lft + QPointF(0, bh));
      leftFace.closeSubpath();
      QLinearGradient lg(lft, lft + QPointF(0, bh));
      lg.setColorAt(0, QColor(0x21, 0x4A, 0x69));
      lg.setColorAt(1, QColor(0x14, 0x30, 0x48));
      p.setPen(QPen(QColor(0x46, 0x84, 0xAC, 130), 1));
      p.setBrush(lg);
      p.drawPath(leftFace);

      QPainterPath rightFace;
      rightFace.moveTo(mid);
      rightFace.lineTo(rgt);
      rightFace.lineTo(rgt + QPointF(0, bh));
      rightFace.lineTo(mid + QPointF(0, bh));
      rightFace.closeSubpath();
      QLinearGradient rg(rgt, mid);
      rg.setColorAt(0, QColor(0x10, 0x26, 0x3B));
      rg.setColorAt(1, QColor(0x18, 0x36, 0x4E));
      p.setPen(QPen(QColor(0x38, 0x6C, 0x92, 120), 1));
      p.setBrush(rg);
      p.drawPath(rightFace);

      // 面板上沿高光，让正面和侧面分开
      p.setPen(QPen(QColor(0x74, 0xBA, 0xDA, 130), 1.2));
      p.drawLine(lft + QPointF(2, 3), mid + QPointF(-2, 3));

      // 左面三条盘位 + 状态灯（灯带发光）
      for (int i = 0; i < 3; ++i) {
        const double y = cy - 34 + th * 2 + 9 + i * 10;
        p.setPen(QPen(QColor(0x05, 0x0D, 0x16, 230), 1));
        p.setBrush(QColor(0x04, 0x0B, 0x13, 236));
        QPainterPath slot;
        slot.moveTo(QPointF(lft.x() + 6, y));
        slot.lineTo(QPointF(mid.x() - 6, y + 4));
        slot.lineTo(QPointF(mid.x() - 6, y + 7));
        slot.lineTo(QPointF(lft.x() + 6, y + 3));
        slot.closeSubpath();
        p.drawPath(slot);

        // 盘位下沿一道金属亮边，三个槽才分得开
        p.setPen(QPen(QColor(0x8A, 0xD2, 0xEC, 90), 1.1));
        p.drawLine(QPointF(lft.x() + 6, y + 3.2), QPointF(mid.x() - 6, y + 7.2));

        const QPointF led(lft.x() + 10, y + 4);
        QRadialGradient ledGlow(led, 6);
        ledGlow.setColorAt(0, QColor(0x5F, 0xF6, 0xD0, 190));
        ledGlow.setColorAt(1, QColor(0x5F, 0xF6, 0xD0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(ledGlow);
        p.drawEllipse(led, 6, 6);
        p.setBrush(QColor(0x7D, 0xF8, 0xFF));
        p.drawEllipse(led, 1.7, 1.7);

        // 硬盘托架把手
        QPainterPath handle;
        handle.moveTo(QPointF(mid.x() - 13, y + 3.2));
        handle.lineTo(QPointF(mid.x() - 9, y + 4.8));
        handle.lineTo(QPointF(mid.x() - 9, y + 7.2));
        handle.lineTo(QPointF(mid.x() - 13, y + 5.6));
        handle.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x49, 0x91, 0xB6));
        p.drawPath(handle);
      }

      // 右面两道散热格栅
      p.setPen(QPen(QColor(0x0A, 0x18, 0x28, 160), 1.2));
      for (int i = 0; i < 2; ++i) {
        const double y = cy - 34 + th * 2 + 14 + i * 8;
        p.drawLine(QPointF(mid.x() + 5, y), QPointF(rgt.x() - 6, y - 4));
      }

      // 顶部悬浮光环：环心压到机箱顶面上，垂直半径收一点，避免被控件上边界裁掉
      const QPointF ring(cx, t.y());
      p.setPen(QPen(QColor(0x4F, 0xEE, 0xE4, 60), 6));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(ring, 23, 7);
      p.setPen(QPen(QColor(0x7D, 0xF8, 0xFF, 210), 1.6));
      p.drawEllipse(ring, 21, 6);
      p.setPen(QPen(QColor(0x7D, 0xF8, 0xFF, 90), 1));
      p.drawEllipse(ring, 15, 4.5);

    } else {
      // 笔记本：屏幕（后仰的薄边框）+ 转轴 + 透视键盘面
      const QRectF scr(cx - 44, cy - 32, 88, 54);
      QLinearGradient bezel(scr.topLeft(), scr.bottomLeft());
      bezel.setColorAt(0, QColor(0x24, 0x3C, 0x54));
      bezel.setColorAt(1, QColor(0x0B, 0x1A, 0x2C));
      p.setBrush(bezel);
      p.setPen(QPen(QColor(0x4A, 0x86, 0xAE, 170), 1));
      p.drawRoundedRect(scr, 4, 4);

      const QRectF inner = scr.adjusted(4, 4, -4, -3);
      QLinearGradient wall(inner.topLeft(), inner.bottomRight());
      wall.setColorAt(0, QColor(0x1D, 0x5C, 0x9E));
      wall.setColorAt(1, QColor(0x0E, 0x2A, 0x4C));
      p.setBrush(wall);
      p.setPen(Qt::NoPen);
      p.drawRoundedRect(inner, 2, 2);

      QPainterPath hill;
      hill.moveTo(inner.left(), inner.bottom() - 2);
      hill.lineTo(inner.left() + inner.width() * 0.30, inner.top() + inner.height() * 0.34);
      hill.lineTo(inner.left() + inner.width() * 0.50, inner.bottom() - 8);
      hill.lineTo(inner.left() + inner.width() * 0.62, inner.top() + inner.height() * 0.44);
      hill.lineTo(inner.right(), inner.bottom() - 2);
      hill.closeSubpath();
      QLinearGradient snow(hill.boundingRect().topLeft(), hill.boundingRect().bottomLeft());
      snow.setColorAt(0, QColor(0xBF, 0xE6, 0xFF));
      snow.setColorAt(1, QColor(0x3A, 0x6E, 0xA8));
      p.setBrush(snow);
      p.drawPath(hill);

      // 屏幕左下角指示灯
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(0x5F, 0xF6, 0xD0));
      p.drawEllipse(QPointF(scr.left() + 3, scr.bottom() - 1.5), 1.5, 1.5);

      // 转轴
      p.setBrush(QColor(0x1A, 0x2E, 0x44));
      p.setPen(QPen(QColor(0x3A, 0x6A, 0x8E, 140), 1));
      p.drawRoundedRect(QRectF(cx - 34, cy + 22, 68, 3), 1.5, 1.5);

      // 键盘面（近大远小的透视梯形）
      QPainterPath deck;
      deck.moveTo(cx - 50, cy + 25);
      deck.lineTo(cx + 50, cy + 25);
      deck.lineTo(cx + 42, cy + 37);
      deck.lineTo(cx - 42, cy + 37);
      deck.closeSubpath();
      QLinearGradient deckGrad(QPointF(cx, cy + 25), QPointF(cx, cy + 37));
      deckGrad.setColorAt(0, QColor(0x35, 0x5E, 0x84));
      deckGrad.setColorAt(1, QColor(0x1B, 0x36, 0x50));
      p.setPen(QPen(QColor(0x4E, 0x8A, 0xB0, 150), 1));
      p.setBrush(deckGrad);
      p.drawPath(deck);

      // 键位纹理：三行逐渐变窄的小横条
      p.setPen(QPen(QColor(0x0E, 0x22, 0x36, 170), 1.4, Qt::SolidLine, Qt::RoundCap));
      for (int r2 = 0; r2 < 3; ++r2) {
        const double yy = cy + 27.5 + r2 * 3.0;
        const double halfW = 40.0 - r2 * 2.0;
        p.drawLine(QPointF(cx - halfW, yy), QPointF(cx + halfW - 12, yy));
      }
      // 触控板
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(0x14, 0x2A, 0x3E));
      p.drawRoundedRect(QRectF(cx - 9, cy + 33, 18, 2.5), 1, 1);
    }
  }

private:
  Kind m_kind;
};

/** CPU / 内存 / 网络：Windows 上取真实值，其它平台返回未知 */
class SysMeter
{
public:
  struct Sample
  {
    int cpu = -1;
    int mem = -1;
    double mbs = -1.0;
  };

  Sample poll()
  {
    Sample s;
#ifdef Q_OS_WIN
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    FILETIME idleTime{}, kernelTime{}, userTime{};
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
      auto toUll = [](const FILETIME &t) {
        return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
      };
      const auto idle = toUll(idleTime);
      const auto kernel = toUll(kernelTime);
      const auto user = toUll(userTime);
      if (m_lastKernel != 0) {
        const auto dIdle = idle - m_lastIdle;
        const auto dKernel = kernel - m_lastKernel;
        const auto dUser = user - m_lastUser;
        const auto total = dKernel + dUser;
        if (total > 0)
          s.cpu = int(100.0 * double(total - dIdle) / double(total));
      }
      m_lastIdle = idle;
      m_lastKernel = kernel;
      m_lastUser = user;
    }

    MEMORYSTATUSEX memStatus{};
    memStatus.dwLength = sizeof(memStatus);
    if (GlobalMemoryStatusEx(&memStatus))
      s.mem = int(memStatus.dwMemoryLoad);

    DWORD size = 0;
    if (GetIfTable(nullptr, &size, FALSE) == ERROR_INSUFFICIENT_BUFFER && size > 0) {
      std::vector<unsigned char> buffer(size);
      auto *table = reinterpret_cast<PMIB_IFTABLE>(buffer.data());
      if (GetIfTable(table, &size, FALSE) == NO_ERROR) {
        unsigned long long inOctets = 0;
        unsigned long long outOctets = 0;
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
          const auto &row = table->table[i];
          if (row.dwType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
          inOctets += row.dwInOctets;
          outOctets += row.dwOutOctets;
        }
        if (m_lastNetMs != 0 && nowMs > m_lastNetMs) {
          const double secs = double(nowMs - m_lastNetMs) / 1000.0;
          const auto delta = (inOctets - m_lastIn) + (outOctets - m_lastOut);
          if (secs > 0.2)
            s.mbs = double(delta) / secs / (1024.0 * 1024.0);
        }
        m_lastIn = inOctets;
        m_lastOut = outOctets;
        m_lastNetMs = nowMs;
      }
    }
#else
    // 非 Windows 平台先留空：界面显示 “—”
#endif
    return s;
  }

private:
  unsigned long long m_lastIdle = 0;
  unsigned long long m_lastKernel = 0;
  unsigned long long m_lastUser = 0;
  unsigned long long m_lastIn = 0;
  unsigned long long m_lastOut = 0;
  qint64 m_lastNetMs = 0;
};

// 图标全部自己画：这台机器没有彩色 emoji 字体，用 emoji 会变成“方块”。
QIcon makeGlyph(const QString &kind, QColor color = QColor(0x5F, 0xE6, 0xD6))
{
  QPixmap pm(28, 28);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.setBrush(Qt::NoBrush);
  const QPointF c(14, 14);

  if (kind == QLatin1String("send")) {
    // 纸飞机：外轮廓折纸 + 一条机翼折线
    QPainterPath plane;
    plane.moveTo(25.0, 5.0);
    plane.lineTo(3.5, 12.5);
    plane.lineTo(12.0, 15.5);
    plane.lineTo(15.0, 23.5);
    plane.closeSubpath();
    p.drawPath(plane);
    p.drawLine(QPointF(12.0, 15.5), QPointF(25.0, 5.0));
  } else if (kind == QLatin1String("copy")) {
    p.drawRoundedRect(QRectF(6, 5, 12, 15), 2, 2);
    p.drawLine(QPointF(17, 9), QPointF(22, 9));
    p.drawLine(QPointF(22, 9), QPointF(22, 23));
    p.drawLine(QPointF(10, 23), QPointF(22, 23));
  } else if (kind == QLatin1String("drag")) {
    p.drawRoundedRect(QRectF(4, 4, 20, 13), 2, 2);
    p.drawLine(QPointF(4, 21), QPointF(24, 21));
    p.drawLine(QPointF(10, 24), QPointF(20, 24));
  } else if (kind == QLatin1String("folder")) {
    p.drawLine(QPointF(4, 9), QPointF(11, 9));
    p.drawLine(QPointF(11, 9), QPointF(13, 12));
    p.drawRoundedRect(QRectF(4, 9, 20, 13), 2, 2);
  } else if (kind == QLatin1String("log")) {
    p.drawRoundedRect(QRectF(7, 4, 14, 20), 2, 2);
    for (int i = 0; i < 3; ++i)
      p.drawLine(QPointF(10, 10 + i * 4), QPointF(18, 10 + i * 4));
  } else if (kind == QLatin1String("swap")) {
    p.drawLine(QPointF(5, 11), QPointF(21, 11));
    p.drawLine(QPointF(17, 7), QPointF(21, 11));
    p.drawLine(QPointF(21, 17), QPointF(5, 17));
    p.drawLine(QPointF(9, 13), QPointF(5, 17));
  } else if (kind == QLatin1String("refresh")) {
    p.drawArc(QRectF(6, 6, 16, 16), 40 * 16, 280 * 16);
    p.drawLine(QPointF(19, 4), QPointF(19, 9));
    p.drawLine(QPointF(19, 9), QPointF(14, 9));
  } else if (kind == QLatin1String("gear")) {
    p.drawEllipse(c, 6, 6);
    p.drawEllipse(c, 2, 2);
    const double u[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.7, 0.7}, {-0.7, 0.7}, {0.7, -0.7}, {-0.7, -0.7}};
    for (int i = 0; i < 8; ++i)
      p.drawLine(QPointF(14 + 7 * u[i][0], 14 + 7 * u[i][1]), QPointF(14 + 10 * u[i][0], 14 + 10 * u[i][1]));
  } else if (kind == QLatin1String("save")) {
    p.drawRoundedRect(QRectF(6, 6, 16, 16), 2, 2);
    p.drawLine(QPointF(14, 9), QPointF(14, 17));
    p.drawLine(QPointF(14, 17), QPointF(10, 13));
    p.drawLine(QPointF(14, 17), QPointF(18, 13));
  } else if (kind == QLatin1String("edit")) {
    p.drawLine(QPointF(7, 21), QPointF(21, 7));
    p.drawLine(QPointF(7, 21), QPointF(11, 21));
    p.drawLine(QPointF(7, 21), QPointF(7, 17));
  } else if (kind == QLatin1String("clock")) {
    p.drawEllipse(c, 8, 8);
    p.drawLine(QPointF(14, 8), QPointF(14, 14));
    p.drawLine(QPointF(14, 14), QPointF(18, 16));
  } else if (kind == QLatin1String("globe")) {
    p.drawEllipse(c, 8, 8);
    p.drawEllipse(c, 3.6, 8);
    p.drawLine(QPointF(6, 14), QPointF(22, 14));
  } else if (kind == QLatin1String("cpu")) {
    p.drawRoundedRect(QRectF(8, 8, 12, 12), 2, 2);
    p.drawRoundedRect(QRectF(11.5, 11.5, 5, 5), 1, 1);
    for (int i = 0; i < 3; ++i) {
      p.drawLine(QPointF(8 + i * 5, 4), QPointF(8 + i * 5, 8));
      p.drawLine(QPointF(8 + i * 5, 20), QPointF(8 + i * 5, 24));
    }
  } else if (kind == QLatin1String("min")) {
    p.drawLine(QPointF(7, 18), QPointF(21, 18));
  } else if (kind == QLatin1String("max")) {
    p.drawRoundedRect(QRectF(7, 8, 14, 12), 2, 2);
  } else if (kind == QLatin1String("close")) {
    p.drawLine(QPointF(8, 8), QPointF(20, 20));
    p.drawLine(QPointF(20, 8), QPointF(8, 20));
  } else if (kind == QLatin1String("menu")) {
    for (int i = 0; i < 3; ++i)
      p.drawLine(QPointF(8, 9 + i * 5), QPointF(20, 9 + i * 5));
  } else if (kind == QLatin1String("chev")) {
    p.drawLine(QPointF(11, 8), QPointF(17, 14));
    p.drawLine(QPointF(17, 14), QPointF(11, 20));
  } else if (kind == QLatin1String("plus")) {
    p.drawLine(QPointF(14, 7), QPointF(14, 21));
    p.drawLine(QPointF(7, 14), QPointF(21, 14));
  } else if (kind == QLatin1String("list")) {
    for (int i = 0; i < 3; ++i) {
      p.drawLine(QPointF(9, 9 + i * 5), QPointF(20, 9 + i * 5));
      p.drawEllipse(QPointF(6, 9 + i * 5), 1.2, 1.2);
    }
  } else if (kind == QLatin1String("grid")) {
    for (int i = 0; i < 2; ++i)
      for (int j = 0; j < 2; ++j)
        p.drawRoundedRect(QRectF(6 + j * 9, 6 + i * 9, 7, 7), 1.5, 1.5);
  }
  p.end();
  return QIcon(pm);
}

} // namespace dash

void MainWindow::setupDashboard()
{
  using dash::makeGlyph;

  // 无边框：标题栏自绘，边框热区在 nativeEvent 的 WM_NCHITTEST 里算，拖动/缩放仍是原生行为
  setWindowFlag(Qt::FramelessWindowHint, true);

  setStyleSheet(QStringLiteral(
      "QWidget#dashPage{background:transparent;}"
      // 卡片：顶部一条柔和高光带 + 轻度透明，透出背景星云，做出玻璃质感
      "QFrame#card{background:qlineargradient(x1:0,y1:0,x2:0,y2:1,"
      "stop:0 rgba(74,148,192,0.28),stop:0.14 rgba(19,42,70,0.79),stop:0.72 rgba(13,29,50,0.77),stop:1 rgba(9,20,34,0.75));"
      "border:1px solid rgba(52,110,150,0.55);border-top:1px solid rgba(150,208,240,0.50);"
      "border-radius:16px;}"
      "QFrame#cardHi{background:qlineargradient(x1:0,y1:0,x2:0,y2:1,"
      "stop:0 rgba(96,190,225,0.32),stop:0.14 rgba(23,58,94,0.81),stop:0.72 rgba(15,34,56,0.78),stop:1 rgba(11,26,46,0.76));"
      "border:1px solid rgba(47,184,212,0.72);border-top:1px solid rgba(190,240,255,0.62);"
      "border-radius:16px;}"
      // 悬停：四边描边整体打亮，配合外发光变亮
      "QFrame#card:hover{border:1px solid rgba(110,232,255,0.90);"
      "border-top:1px solid rgba(210,250,255,0.95);}"
      "QFrame#cardHi:hover{border:1px solid rgba(130,240,255,0.95);"
      "border-top:1px solid rgba(225,253,255,0.98);}"
      "QFrame#txRow{background:#12263F;border:1px solid #1E3C5E;border-radius:12px;}"
      "QFrame#bottomBar{background:#0C1B2D;border:1px solid #1B3552;border-radius:14px;}"
      "QWidget#accentBar{background:#38D9F0;border-radius:2px;}"
      "QLabel{color:#E6F1FA;}"
      "QWidget#iconPlaque{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #1B6C7C,stop:1 #0E3A55);border-radius:9px;}"
      "QWidget#iconPlaqueOn{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #1E8F7F,stop:1 #0F5A6B);border-radius:9px;}"
      // 四个快捷操作图标底衬各自配色：发送青、自启绿、拖拽靛、接收蓝
      "QWidget#plaqueSend{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #1A93AC,stop:1 #0C4055);border:1px solid rgba(72,226,247,0.65);border-radius:10px;}"
      "QWidget#plaqueAuto{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #17A87C,stop:1 #0B4A3D);border:1px solid rgba(80,240,190,0.60);border-radius:10px;}"
      "QWidget#plaqueDrag{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #4545B0,stop:1 #1A1C50);border:1px solid rgba(160,170,255,0.60);border-radius:10px;}"
      "QWidget#plaqueRecv{background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
      "stop:0 #2B76B8,stop:1 #0E2C48);border:1px solid rgba(120,190,255,0.60);border-radius:10px;}"
      "QLabel#brand{color:#FFFFFF;font-size:25px;font-weight:700;letter-spacing:2px;}"
      "QLabel#vchip{color:#9FD3E8;font-size:13px;font-weight:600;background:transparent;"
      "border:none;padding:0px 0px 0px 2px;}"
      "QLabel#h1{color:#F3FAFF;font-size:20px;font-weight:700;letter-spacing:1px;}"
      // 下列字号做 1.25 倍补偿：主界面整体 0.8 缩放后，这些小字保持原来的物理尺寸
      "QLabel#clock{color:#9FB6CE;font-size:15px;}"
      "QLabel#muted{color:#8FA6BF;font-size:15px;}"
      "QLabel#small{color:#8FA6BF;font-size:11px;}"
      "QLabel#big{color:#F4FAFF;font-size:18px;font-weight:700;}"
      "QLabel#nodeTitle{color:#E6F1FA;font-size:14px;font-weight:600;}"
      "QLabel#metricKey{color:#8FA6BF;font-size:14px;}"
      "QLabel#metricVal{color:#F4FAFF;font-size:19px;font-weight:700;}"
      "QLabel#chip{background:#0E3B3A;color:#7BF3E2;border:1px solid #2FD8C5;"
      "border-radius:10px;padding:3px 12px;font-size:11px;}"
      "QLabel#chipMuted{background:#182F4C;color:#A9C1DA;border:1px solid #2A4A6E;"
      "border-radius:10px;padding:3px 12px;font-size:11px;}"
      "QLabel#osPill{background:#183455;color:#CFE7FF;border:1px solid #2C5479;"
      "border-radius:10px;padding:3px 12px;font-size:11px;}"
      "QLabel#arcPill{background:#0F3546;color:#8FF0FF;border:1px solid #2FD8C5;"
      "border-radius:12px;padding:4px 14px;font-size:12px;font-weight:600;}"
      "QLabel#dotOn{color:#31E1A6;font-size:15px;}"
      "QLabel#dotOff{color:#5F7691;font-size:15px;}"
      "QWidget#metricIco{background:rgba(47,184,212,0.13);border:1px solid rgba(90,190,220,0.42);"
      "border-radius:10px;}"
      "QLabel#fileBadge{background:#1B3A5C;color:#BFE4FF;border:1px solid #2B5479;"
      "border-radius:11px;font-size:12px;font-weight:700;}"
      "QFrame#txRow{background:rgba(13,30,50,0.55);border:1px solid rgba(35,64,92,0.55);"
      "border-radius:12px;}"
      "QLabel#txName{color:#EFF7FF;font-size:14px;font-weight:700;}"
      "QLabel#txSize{color:#7E96B2;font-size:11px;}"
      "QLabel#txPct{color:#8FF0FF;font-size:20px;font-weight:700;}"
      "QLabel#lblComputerName{color:#F4FAFF;font-size:18px;font-weight:700;}"
      "QLabel#lblIpAddresses{color:#8FA6BF;font-size:11px;}"
      "QLabel#tileTitle{color:#EFF7FF;font-size:16px;font-weight:600;}"
      "QLabel#tileSub{color:#8FA6BF;font-size:13px;}"
      "QPushButton{background:#152B45;color:#D7E4F5;border:1px solid #23405C;"
      "border-radius:10px;padding:6px 12px;font-size:12px;}"
      "QPushButton:hover{background:#1B3552;border-color:#38D9F0;}"
      "QPushButton:pressed{background:#112240;}"
      "QPushButton#winBtn{background:transparent;border:none;border-radius:9px;padding:0px;}"
      "QPushButton#winBtn:hover{background:#1D3A5A;}"
      "QPushButton#winClose{background:transparent;border:none;border-radius:9px;padding:0px;}"
      "QPushButton#winClose:hover{background:#D8484F;}"
      // 右列四格合成一张玻璃卡：容器给圆角和描边，行与行之间用 1px 分隔线
      "QWidget#tileStack{background:qlineargradient(x1:0,y1:0,x2:0,y2:1,"
      "stop:0 rgba(74,148,192,0.26),stop:0.14 rgba(19,42,70,0.79),stop:0.72 rgba(13,29,50,0.77),stop:1 rgba(9,20,34,0.75));"
      "border:1px solid rgba(52,110,150,0.55);border-top:1px solid rgba(150,208,240,0.50);"
      "border-radius:14px;}"
      "QFrame#tileSep{background:rgba(45,88,128,0.42);}"
      // 磁贴：容器里只做透明行，hover 才铺一层极淡的青
      "QPushButton#tile,QPushButton#tilePrimary,QPushButton#tileToggle{background:transparent;"
      "border:none;border-radius:0px;padding:0px;text-align:left;}"
      "QPushButton#tile:hover,QPushButton#tilePrimary:hover,QPushButton#tileToggle:hover{"
      "background:rgba(56,217,240,0.07);}"
      "QPushButton#tileToggle:checked{background:rgba(56,217,240,0.05);}"
      "QPushButton#tilePrimary{border-top-left-radius:13px;border-top-right-radius:13px;}"
      "QPushButton#tile{border-bottom-left-radius:13px;border-bottom-right-radius:13px;}"
      "QPushButton#iconBtn{background:transparent;border:1px solid #23405C;border-radius:8px;padding:0px;}"
      "QPushButton#iconBtn:hover{border-color:#38D9F0;}"
      "QPushButton#ghostBtn{background:transparent;border:1px solid #2A4A6E;border-radius:10px;"
      "padding:4px 12px;font-size:12px;}"
      "QPushButton#ghostBtn:hover{border-color:#38D9F0;color:#8FF0FF;}"
      "QPushButton#btnEditName{background:transparent;border:none;padding:0px;}"
      "QRadioButton{color:#9FB6CE;padding:5px 14px;border-radius:12px;background:#16304C;font-size:15px;}"
      "QRadioButton:checked{color:#7BF3E2;background:#0E3B3A;border:1px solid #38D9F0;}"
      "QRadioButton::indicator{width:0px;height:0px;}"
      "QComboBox{background:#152B45;color:#E6EEF8;border:1px solid #24405F;border-radius:7px;padding:3px 8px;}"
      "QLineEdit{background:transparent;color:#F4FAFF;border:none;font-size:16px;font-weight:700;}"
      "QListWidget{background:transparent;border:none;}"
      "QListWidget::item{border:none;padding:0px;margin:0px 0px 8px 0px;}"
      "QProgressBar{background:#0E2138;border:1px solid #1B3350;border-radius:4px;"
      "height:7px;max-height:7px;color:transparent;}"
      "QProgressBar::chunk{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
      "stop:0 #2FD8C5,stop:1 #4FE0A8);border-radius:4px;}"
      "QMenuBar{background:transparent;color:#C6D6EA;}"
      "QMenu{background:#0F2036;color:#D7E4F5;border:1px solid #1D3A5C;}"
      "QStatusBar{background:#0A1421;color:#8FA6BF;}"
  ));

  if (auto *mb = menuBar())
    mb->setVisible(false);
  // 设计稿底部是自绘状态条，原来的系统状态栏那行“未在运行”去掉，省出 20px 给快捷操作
  if (m_statusBar)
    m_statusBar->hide();

  auto *page = new dash::StarPage(this);
  page->setMinimumSize(960, 620);
  page->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  auto *outer = new QVBoxLayout(page);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  // ---------------- 标题栏 ----------------
  auto *titleBar = new dash::TitleBar(page);
  auto *tb = new QHBoxLayout(titleBar);
  tb->setContentsMargins(64, 0, 12, 0);
  tb->setSpacing(10);

  auto *brand = new QLabel(tr("七谷智能"), titleBar);
  brand->setObjectName(QStringLiteral("brand"));
  tb->addWidget(brand);
  auto *vchip = new QLabel(QString::fromLatin1(kBrandVersion), titleBar);
  vchip->setObjectName(QStringLiteral("vchip"));
  vchip->setFixedHeight(22);
  vchip->setAlignment(Qt::AlignCenter);
  vchip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  tb->addWidget(vchip);
  tb->addStretch(1);

  // 模式胶囊和 ≡ 菜单都挪到「机群视图」那一行，标题栏只留品牌、版本和三个窗口按钮
  ui->rbModeServer->setText(tr("服务器"));
  ui->rbModeServer->setToolTip(tr("使用本机的键盘和鼠标（把本机当作服务器）"));
  ui->rbModeClient->setText(tr("客户端"));
  ui->rbModeClient->setToolTip(tr("使用另一台电脑的鼠标和键盘（把本机当作客户端）"));

  auto makeWinBtn = [titleBar](const QString &glyph, const QString &name) {
    auto *b = new QPushButton(titleBar);
    b->setObjectName(name);
    b->setFixedSize(38, 34);
    b->setFlat(true);
    b->setIcon(makeGlyph(glyph, QColor(0xC9, 0xDC, 0xF0)));
    b->setIconSize(QSize(18, 18));
    b->setCursor(Qt::PointingHandCursor);
    return b;
  };
  auto *btnMenu = makeWinBtn(QStringLiteral("menu"), QStringLiteral("iconBtn"));
  auto *btnMin = makeWinBtn(QStringLiteral("min"), QStringLiteral("winBtn"));
  auto *btnMax = makeWinBtn(QStringLiteral("max"), QStringLiteral("winBtn"));
  auto *btnClose = makeWinBtn(QStringLiteral("close"), QStringLiteral("winClose"));
  tb->addWidget(btnMin);
  tb->addWidget(btnMax);
  tb->addWidget(btnClose);
  outer->addWidget(titleBar);

  connect(btnMin, &QPushButton::clicked, this, &QWidget::showMinimized);
  connect(btnMax, &QPushButton::clicked, this, [this] {
    if (isMaximized())
      showNormal();
    else
      showMaximized();
  });
  connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
  connect(btnMenu, &QPushButton::clicked, this, [this, btnMenu] {
    QMenu popup(this);
    if (auto *mb = menuBar()) {
      for (auto *top : mb->actions()) {
        auto *sub = top->menu();
        if (sub == nullptr) {
          if (!top->isSeparator())
            popup.addAction(top);
          continue;
        }
        for (auto *act : sub->actions()) {
          if (act->isSeparator())
            popup.addSeparator();
          else
            popup.addAction(act);
        }
      }
    }
    popup.exec(btnMenu->mapToGlobal(QPoint(0, btnMenu->height() + 4)));
  });

  // ---------------- 内容区 ----------------
  auto *content = new QWidget(page);
  auto *cl = new QVBoxLayout(content);
  cl->setContentsMargins(20, 12, 20, 10);
  cl->setSpacing(8);
  outer->addWidget(content, 1);

  const QDateTime startedAt = QDateTime::currentDateTime();

  auto caption = [](const QString &text, QWidget *parent) {
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("small"));
    return l;
  };

  // ---------------- 分区标题 ----------------
  auto *secRow = new QHBoxLayout;
  secRow->setSpacing(0);
  auto *accent = new QWidget(content);
  accent->setObjectName(QStringLiteral("accentBar"));
  accent->setFixedSize(3, 20);
  secRow->addWidget(accent);
  secRow->addSpacing(9);
  auto *fleetTitle = new QLabel(tr("机群视图"), content);
  fleetTitle->setObjectName(QStringLiteral("h1"));
  secRow->addWidget(fleetTitle);
  // 用户要求：服务器/客户端、菜单、时钟这一组紧跟「机群视图」标题靠左对齐
  // （原来这里的 addStretch 把它们顶到了右边）；弹簧改放到账号区之前。
  secRow->addSpacing(14);
  ui->widgetModeSelection->setParent(content);
  ui->widgetModeSelection->show();
  secRow->addWidget(ui->widgetModeSelection);
  secRow->addSpacing(12);
  btnMenu->setFixedSize(28, 26);
  btnMenu->setIconSize(QSize(16, 16));
  secRow->addWidget(btnMenu);
  secRow->addSpacing(12);
  m_clock = new QLabel(content);
  m_clock->setObjectName(QStringLiteral("clock"));
  secRow->addWidget(m_clock);

  // 弹簧放这里：左边是「机群视图 + 模式/菜单/时钟」，右边是账号区
  secRow->addStretch(1);

  // 账号体系：标题栏显示等级徽章 + 已登录账号 + 退出登录按钮
  m_levelChip = new QLabel(content);
  m_levelChip->setObjectName(QStringLiteral("levelChip"));
  m_levelChip->setText(QStringLiteral("试用"));
  m_levelChip->setStyleSheet(QStringLiteral(
      "QLabel#levelChip {"
      "  color: #C8D6E5; background: rgba(150,160,180,0.14);"
      "  border: 1px solid rgba(160,175,195,0.35); border-radius: 11px;"
      "  padding: 2px 9px; font-size: 13px; font-weight: 600; }"
  ));
  secRow->addWidget(m_levelChip);

  m_accountChip = new QLabel(content);
  m_accountChip->setObjectName(QStringLiteral("accountChip"));
  m_accountChip->setToolTip(tr("当前登录账号"));
  m_accountChip->setStyleSheet(QStringLiteral(
      "QLabel#accountChip {"
      "  color: #9FE8FF; background: rgba(79,195,247,0.12);"
      "  border: 1px solid rgba(79,195,247,0.35); border-radius: 11px;"
      "  padding: 2px 10px; font-size: 14px; max-width: 300px; }"
  ));
  secRow->addWidget(m_accountChip);
  auto *btnLogout = new QPushButton(tr("退出登录"), content);
  btnLogout->setObjectName(QStringLiteral("logoutBtn"));
  btnLogout->setCursor(Qt::PointingHandCursor);
  btnLogout->setStyleSheet(QStringLiteral(
      "QPushButton#logoutBtn {"
      "  color: #8FA6C4; background: transparent; border: 1px solid #2A3A54;"
      "  border-radius: 6px; padding: 3px 10px; font-size: 14px; }"
      "QPushButton#logoutBtn:hover { color: #FF8A96; border-color: #FF6B7A; }"
  ));
  secRow->addWidget(btnLogout);
  connect(btnLogout, &QPushButton::clicked, this, &MainWindow::logout);
  cl->addLayout(secRow);

  // 配置/启动/重启这一条原来是贴在底部的，压着状态栏；挪到「机群视图」标题下面作为工具行，
  // 底部就只剩剪贴板同步、边缘传输两个状态和日志按钮，和设计稿一致
  ui->widgetModeOptions->setParent(content);
  ui->widgetModeOptions->show();
  // 服务器/客户端两套工具行高度不同（客户端多了连接下拉和探测按钮），
  // 不锁高会导致切换模式时机群视图整体上下跳；统一 48px，内容垂直居中
  ui->widgetModeOptions->setFixedHeight(48);
  cl->addWidget(ui->widgetModeOptions);

  // 消息滚动提示条：替代阻塞式「已连接」弹窗，连接/传输事件以跑马灯形式在界面内滚动提示
  m_tickerBar = new QFrame(content);
  m_tickerBar->setObjectName(QStringLiteral("tickerBar"));
  m_tickerBar->setFixedHeight(34);
  m_tickerBar->setAttribute(Qt::WA_StyledBackground, true);
  m_tickerBar->setStyleSheet(QStringLiteral(
      "QFrame#tickerBar{"
      "  background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
      "    stop:0 rgba(38,196,214,0.24),stop:1 rgba(20,52,78,0.62));"
      "  border:1px solid rgba(77,208,225,0.45);border-radius:8px;}"
  ));
  m_tickerLabel = new QLabel(m_tickerBar);
  m_tickerLabel->setObjectName(QStringLiteral("tickerText"));
  m_tickerLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  m_tickerLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  m_tickerLabel->setStyleSheet(QStringLiteral(
      "QLabel#tickerText{color:#B6F5F2;font-size:13px;font-weight:600;background:transparent;}"
  ));
  m_tickerBar->hide();
  m_tickerTimer = new QTimer(this);
  connect(m_tickerTimer, &QTimer::timeout, this, &MainWindow::tickTicker);

  auto mkMetric = [](const QString &glyph, const QString &key, const QString &val, QWidget *parent) {
    auto *box = new QWidget(parent);
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(7);
    // 图标外面套一层浅青圆底，和设计稿一致
    auto *plate = new QWidget(box);
    plate->setObjectName(QStringLiteral("metricIco"));
    plate->setAttribute(Qt::WA_StyledBackground, true);
    plate->setFixedSize(20, 20);
    auto *pl = new QVBoxLayout(plate);
    pl->setContentsMargins(0, 0, 0, 0);
    auto *ic = new QLabel(plate);
    ic->setPixmap(makeGlyph(glyph, QColor(0x7F, 0xD8, 0xE8)).pixmap(12, 12));
    ic->setAlignment(Qt::AlignCenter);
    pl->addWidget(ic, 0, Qt::AlignCenter);
    h->addWidget(plate, 0, Qt::AlignVCenter);
    auto *col = new QVBoxLayout;
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    auto *k = new QLabel(key, box);
    k->setObjectName(QStringLiteral("metricKey"));
    col->addWidget(k);
    auto *v = new QLabel(val, box);
    v->setObjectName(QStringLiteral("metricVal"));
    col->addWidget(v);
    h->addLayout(col, 1);
    return std::make_pair(box, v);
  };

  auto *fleet = new QHBoxLayout;
  fleet->setSpacing(14);

  // ---------- 本机卡 ----------
  auto *localCard = new QFrame(content);
  localCard->setObjectName(QStringLiteral("cardHi"));
  auto *ll = new QVBoxLayout(localCard);
  ll->setContentsMargins(12, 8, 12, 8);
  ll->setSpacing(6);

  auto *lHead = new QHBoxLayout;
  lHead->setSpacing(7);
  auto *lDot = new QLabel(QStringLiteral("●"), localCard);
  lDot->setObjectName(QStringLiteral("dotOn"));
  lHead->addWidget(lDot);

  // 名字在上、IP 在下：.ui 里原来那行换成竖排，按钮和输入框原样保留（改名逻辑不变）
  {
    auto *host = ui->widget;
    if (auto *old = host->layout()) {
      while (old->count() > 0)
        delete old->takeAt(0);
      delete old;
    }
    auto *col = new QVBoxLayout(host);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    auto *row1 = new QHBoxLayout;
    row1->setSpacing(6);
    row1->addWidget(ui->lblComputerName);
    row1->addWidget(ui->lineEditName, 1);
    row1->addWidget(ui->btnEditName);
    row1->addStretch(1);
    col->addLayout(row1);
    col->addWidget(ui->lblIpAddresses);
    ui->labelComputerName->hide();
    ui->lineEditName->hide();
    host->setMinimumHeight(0);
    host->setMaximumHeight(QWIDGETSIZE_MAX);
    host->setParent(localCard);
    host->show();
  }
  lHead->addWidget(ui->widget, 1);
  m_localChip = new QLabel(tr("服务器"), localCard);
  m_localChip->setObjectName(QStringLiteral("chip"));
  lHead->addWidget(m_localChip, 0, Qt::AlignTop);
  ll->addLayout(lHead);

  auto *lArtCol = new QVBoxLayout;
  lArtCol->setSpacing(6);
  auto *lArt = new dash::NodeArt(dash::NodeArt::Server, localCard);
  lArt->setFixedSize(92, 88);
  lArtCol->addWidget(lArt, 0, Qt::AlignHCenter);
  auto *lOs = new QLabel(tr("Windows %1").arg(QSysInfo::productVersion()), localCard);
  lOs->setObjectName(QStringLiteral("osPill"));
  lOs->setAlignment(Qt::AlignCenter);
  lArtCol->addWidget(lOs, 0, Qt::AlignHCenter);
  lArtCol->addStretch(1);
  ll->addLayout(lArtCol, 1);

  auto *lMetrics = new QHBoxLayout;
  lMetrics->setSpacing(0);
  auto lm1 = mkMetric(QStringLiteral("clock"), tr("运行时长"), tr("—"), localCard);
  m_uptime = lm1.second;
  auto lm2 = mkMetric(QStringLiteral("globe"), tr("网络流量"), tr("—"), localCard);
  m_net = lm2.second;
  auto lm3 = mkMetric(QStringLiteral("cpu"), tr("处理器 / 内存"), tr("—"), localCard);
  m_cpu = lm3.second;
  lMetrics->addWidget(lm1.first, 1);
  lMetrics->addWidget(lm2.first, 1);
  lMetrics->addWidget(lm3.first, 1);
  ll->addLayout(lMetrics);
  auto glow = new QGraphicsDropShadowEffect(localCard);
  glow->setBlurRadius(28);
  glow->setColor(QColor(0x2F, 0xD8, 0xC5, 70));
  glow->setOffset(0, 0);
  localCard->setGraphicsEffect(glow);
  // 鼠标指到卡片上，四边描边和外发光一起亮起来
  localCard->setAttribute(Qt::WA_Hover, true);
  localCard->setMouseTracking(true);
  localCard->installEventFilter(new dash::CardHoverGlow(glow, QColor(0x2F, 0xD8, 0xC5, 70),
                                                        QColor(0x8F, 0xF8, 0xFF, 170), 28, 42, localCard));
  fleet->addWidget(localCard, 1);

  // ---------- 中间连线 ----------
  auto *arc = new dash::LinkArc(content);
  auto *av = new QVBoxLayout(arc);
  av->setContentsMargins(0, 0, 0, 0);
  av->setSpacing(0);
  av->addStretch(1);
  m_arcLatency = new QLabel(tr("局域网"), arc);
  m_arcLatency->setObjectName(QStringLiteral("arcPill"));
  m_arcLatency->setAlignment(Qt::AlignCenter);
  av->addWidget(m_arcLatency, 0, Qt::AlignHCenter);
  av->addSpacing(5);
  m_linkState = new QLabel(tr("空闲"), arc);
  m_linkState->setObjectName(QStringLiteral("small"));
  m_linkState->setAlignment(Qt::AlignCenter);
  av->addWidget(m_linkState, 0, Qt::AlignHCenter);
  av->addStretch(1);
  fleet->addWidget(arc, 0);

  // ---------- 对端卡 ----------
  auto *peerCard = new QFrame(content);
  peerCard->setObjectName(QStringLiteral("card"));
  auto *pl = new QVBoxLayout(peerCard);
  pl->setContentsMargins(12, 8, 12, 8);
  pl->setSpacing(6);

  auto *pHead = new QHBoxLayout;
  pHead->setSpacing(7);
  auto *pDot = new QLabel(QStringLiteral("●"), peerCard);
  m_peerDot = pDot;
  pDot->setObjectName(QStringLiteral("dotOff"));
  pHead->addWidget(pDot);
  auto *pCol = new QVBoxLayout;
  pCol->setSpacing(0);
  m_peerName = new QLabel(tr("等待连接"), peerCard);
  m_peerName->setObjectName(QStringLiteral("big"));
  pCol->addWidget(m_peerName);
  m_peerIp = new QLabel(tr("未发现设备"), peerCard);
  m_peerIp->setObjectName(QStringLiteral("small"));
  pCol->addWidget(m_peerIp);
  pHead->addLayout(pCol, 1);
  m_peerChip = new QLabel(tr("客户端"), peerCard);
  m_peerChip->setObjectName(QStringLiteral("chipMuted"));
  pHead->addWidget(m_peerChip, 0, Qt::AlignTop);
  pl->addLayout(pHead);

  auto *pArtCol = new QVBoxLayout;
  pArtCol->setSpacing(6);
  auto *pArt = new dash::NodeArt(dash::NodeArt::Laptop, peerCard);
  pArt->setFixedSize(92, 88);
  pArtCol->addWidget(pArt, 0, Qt::AlignHCenter);
  m_peerOs = new QLabel(tr("待识别"), peerCard);
  m_peerOs->setObjectName(QStringLiteral("osPill"));
  m_peerOs->setAlignment(Qt::AlignCenter);
  pArtCol->addWidget(m_peerOs, 0, Qt::AlignHCenter);
  pArtCol->addStretch(1);
  pl->addLayout(pArtCol, 1);

  auto *pMetrics = new QHBoxLayout;
  pMetrics->setSpacing(0);
  // 对端和本机用同一套三指标，结构对称；拿不到的数据一律置灰显示「—」，不编造
  auto pm1 = mkMetric(QStringLiteral("clock"), tr("运行时长"), tr("—"), peerCard);
  m_peerUptime = pm1.second;
  auto pm2 = mkMetric(QStringLiteral("globe"), tr("网络流量"), tr("—"), peerCard);
  m_peerNet = pm2.second;
  auto pm3 = mkMetric(QStringLiteral("cpu"), tr("连接方式"), tr("—"), peerCard);
  m_peerCpu = pm3.second;
  pMetrics->addWidget(pm1.first, 1);
  pMetrics->addWidget(pm2.first, 1);
  pMetrics->addWidget(pm3.first, 1);
  pl->addLayout(pMetrics);
  // 对端卡也带一层外发光，两张卡视觉重量才对等
  auto peerGlow = new QGraphicsDropShadowEffect(peerCard);
  peerGlow->setBlurRadius(26);
  peerGlow->setColor(QColor(0x2F, 0xB8, 0xD4, 46));
  peerGlow->setOffset(0, 0);
  peerCard->setGraphicsEffect(peerGlow);
  peerCard->setAttribute(Qt::WA_Hover, true);
  peerCard->setMouseTracking(true);
  peerCard->installEventFilter(new dash::CardHoverGlow(peerGlow, QColor(0x2F, 0xB8, 0xD4, 46),
                                                       QColor(0x8F, 0xF8, 0xFF, 150), 26, 40, peerCard));
  fleet->addWidget(peerCard, 1);
  // 让节点卡这一行吃掉窗口多出来的高度，队列/快捷操作和底部状态条就始终贴着底，不留空档
  cl->addLayout(fleet, 1);

  // ---------------- 主体：队列 + 快捷操作 ----------------
  auto *body = new QHBoxLayout;
  body->setSpacing(14);

  auto *queueCard = new QFrame(content);
  queueCard->setObjectName(QStringLiteral("card"));
  auto *ql = new QVBoxLayout(queueCard);
  ql->setContentsMargins(16, 12, 16, 10);
  ql->setSpacing(6);

  auto *qHead = new QHBoxLayout;
  qHead->setSpacing(6);
  auto *qTitleWrap = new QHBoxLayout;
  qTitleWrap->setSpacing(8);
  auto *qBar = new QWidget(queueCard);
  qBar->setObjectName(QStringLiteral("accentBar"));
  qBar->setFixedSize(3, 16);
  qTitleWrap->addWidget(qBar);
  auto *qTitle = new QLabel(tr("传输队列"), queueCard);
  qTitle->setObjectName(QStringLiteral("h1"));
  qTitleWrap->addWidget(qTitle);
  qHead->addLayout(qTitleWrap);
  qHead->addStretch(1);
  m_queueCount = caption(tr("0 项"), queueCard);
  qHead->addWidget(m_queueCount);
  qHead->addSpacing(6);
  auto mkIconBtn = [queueCard](const QString &glyph) {
    auto *b = new QPushButton(queueCard);
    b->setObjectName(QStringLiteral("iconBtn"));
    b->setFixedSize(28, 26);
    b->setIcon(makeGlyph(glyph, QColor(0x9F, 0xC3, 0xDC)));
    b->setIconSize(QSize(16, 16));
    b->setCursor(Qt::PointingHandCursor);
    return b;
  };
  auto *btnAdd = mkIconBtn(QStringLiteral("plus"));
  auto *btnListView = mkIconBtn(QStringLiteral("list"));
  auto *btnGrid = mkIconBtn(QStringLiteral("grid"));
  qHead->addWidget(btnAdd);
  qHead->addWidget(btnListView);
  qHead->addWidget(btnGrid);
  ql->addLayout(qHead);

  m_txList = new QListWidget(queueCard);
  m_txList->setMinimumHeight(108);
  m_txList->setFocusPolicy(Qt::NoFocus);
  m_txList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_txList->setSpacing(0);
  ql->addWidget(m_txList, 1);

  m_queueEmpty = new QLabel(tr("暂无传输 — 按住文件拖到屏幕边缘，或用右侧「发送文件」"), queueCard);
  m_queueEmpty->setObjectName(QStringLiteral("small"));
  m_queueEmpty->setAlignment(Qt::AlignCenter);
  ql->addWidget(m_queueEmpty);
  body->addWidget(queueCard, 1);

  // ---------- 快捷操作 ----------
  auto *sideWrap = new QWidget(content);
  sideWrap->setFixedWidth(242);
  auto *side = new QVBoxLayout(sideWrap);
  side->setContentsMargins(0, 0, 0, 0);
  side->setSpacing(8);

  auto *sideHead = new QHBoxLayout;
  sideHead->setSpacing(8);
  auto *sBar = new QWidget(sideWrap);
  sBar->setObjectName(QStringLiteral("accentBar"));
  sBar->setFixedSize(3, 16);
  sideHead->addWidget(sBar);
  auto *sideTitle = new QLabel(tr("快捷操作"), sideWrap);
  sideTitle->setObjectName(QStringLiteral("h1"));
  sideHead->addWidget(sideTitle);
  sideHead->addStretch(1);
  side->addLayout(sideHead);

  auto *tileHost = new QWidget(sideWrap);
  tileHost->setObjectName(QStringLiteral("tileStack"));
  auto *tileCol = new QVBoxLayout(tileHost);
  tileCol->setContentsMargins(0, 2, 0, 2);
  tileCol->setSpacing(0);

  // 行间 1px 分隔线，四格看起来是一张卡里的四行
  auto mkSep = [tileHost]() {
    auto *s = new QFrame(tileHost);
    s->setObjectName(QStringLiteral("tileSep"));
    s->setFixedHeight(1);
    s->setFrameShape(QFrame::NoFrame);
    s->setAttribute(Qt::WA_StyledBackground, true);
    return s;
  };

  auto mkTile = [tileHost](const QString &objectName, const QString &glyph, const QString &title,
                           const QString &sub, bool chevron, bool checkable) {
    auto *b = new QPushButton(tileHost);
    b->setObjectName(objectName);
    b->setCheckable(checkable);
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumHeight(44);
    b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    auto *h = new QHBoxLayout(b);
    h->setContentsMargins(12, 5, 12, 5);
    h->setSpacing(10);
    auto *plaque = new QWidget(b);
    // 每格图标底衬按功能配色，和设计稿的彩色图标观感对齐
    QString plaqueName = QStringLiteral("iconPlaque");
    QColor glyphColor(0xE4, 0xFF, 0xFF);
    if (glyph == QLatin1String("send")) {
      plaqueName = QStringLiteral("plaqueSend");
      glyphColor = QColor(0x9D, 0xF7, 0xFF);
    } else if (glyph == QLatin1String("clock")) {
      plaqueName = QStringLiteral("plaqueAuto");
      glyphColor = QColor(0xC8, 0xFF, 0xE4);
    } else if (glyph == QLatin1String("drag")) {
      plaqueName = QStringLiteral("plaqueDrag");
      glyphColor = QColor(0xDC, 0xE4, 0xFF);
    } else if (glyph == QLatin1String("folder")) {
      plaqueName = QStringLiteral("plaqueRecv");
      glyphColor = QColor(0xCF, 0xE6, 0xFF);
    }
    plaque->setObjectName(plaqueName);
    plaque->setFixedSize(30, 30);
    plaque->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *pkl = new QVBoxLayout(plaque);
    pkl->setContentsMargins(0, 0, 0, 0);
    auto *ic = new QLabel(plaque);
    ic->setPixmap(makeGlyph(glyph, glyphColor).pixmap(18, 18));
    ic->setAlignment(Qt::AlignCenter);
    ic->setAttribute(Qt::WA_TransparentForMouseEvents);
    pkl->addWidget(ic, 0, Qt::AlignCenter);
    h->addWidget(plaque, 0, Qt::AlignVCenter);
    auto *col = new QVBoxLayout;
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(1);
    auto *t = new QLabel(title, b);
    t->setObjectName(QStringLiteral("tileTitle"));
    t->setWordWrap(false);
    t->setAttribute(Qt::WA_TransparentForMouseEvents);
    col->addWidget(t);
    auto *s = new QLabel(sub, b);
    s->setObjectName(QStringLiteral("tileSub"));
    s->setWordWrap(false);
    s->setAttribute(Qt::WA_TransparentForMouseEvents);
    col->addWidget(s);
    h->addLayout(col, 1);
    if (chevron) {
      auto *ch = new QLabel(b);
      ch->setPixmap(makeGlyph(QStringLiteral("chev"), QColor(0x7F, 0x99, 0xB5)).pixmap(16, 16));
      ch->setFixedSize(18, 18);
      ch->setAttribute(Qt::WA_TransparentForMouseEvents);
      h->addWidget(ch, 0, Qt::AlignVCenter);
    }
    if (checkable) {
      // 开关类磁贴最右边一颗圆点：开着亮绿，关着暗灰
      auto *dot = new QLabel(QStringLiteral("●"), b);
      dot->setObjectName(QStringLiteral("tileDot"));
      dot->setFixedWidth(12);
      dot->setAlignment(Qt::AlignCenter);
      dot->setStyleSheet(QStringLiteral("color:#3E556E;"));
      dot->setAttribute(Qt::WA_TransparentForMouseEvents);
      h->addWidget(dot, 0, Qt::AlignVCenter);
    }
    return std::make_pair(b, s);
  };

  auto setTileDot = [](QPushButton *b, bool on) {
    if (auto *d = b->findChild<QLabel *>(QStringLiteral("tileDot")))
      d->setStyleSheet(on ? QStringLiteral("color:#31E1A6;") : QStringLiteral("color:#3E556E;"));
  };

  auto tileSend = mkTile(QStringLiteral("tilePrimary"), QStringLiteral("send"), tr("发送文件"),
                         tr("选择文件立刻发到对端"), true, false);
  tileCol->addWidget(tileSend.first);
  tileCol->addWidget(mkSep());

  auto tileAuto = mkTile(QStringLiteral("tileToggle"), QStringLiteral("clock"), tr("开机自启"),
                         tr("随 Windows 登录自动运行"), false, true);
  auto *btnAuto = tileAuto.first;
  m_tileAutoSub = tileAuto.second;
  btnAuto->setChecked(isAutoRunEnabled());
  m_tileAutoSub->setText(btnAuto->isChecked() ? tr("已开启 · 登录后自动运行") : tr("已关闭 · 点一下开启"));
  setTileDot(btnAuto, btnAuto->isChecked());
  tileCol->addWidget(btnAuto);
  tileCol->addWidget(mkSep());

  auto tileEdge = mkTile(QStringLiteral("tileToggle"), QStringLiteral("drag"), tr("跨屏拖拽"),
                         tr("按住文件拖到屏幕边即发出"), false, true);
  auto *btnEdge = tileEdge.first;
  m_tileEdgeSub = tileEdge.second;
  btnEdge->setChecked(Settings::value(QStringLiteral("gui/edgeDrop")).isValid()
                          ? Settings::value(QStringLiteral("gui/edgeDrop")).toBool()
                          : true);
  m_tileEdgeSub->setText(btnEdge->isChecked() ? tr("已开启 · 拖到边缘即发出") : tr("已关闭 · 点一下重新启用"));
  setTileDot(btnEdge, btnEdge->isChecked());
  tileCol->addWidget(btnEdge);
  tileCol->addWidget(mkSep());

  m_btnReceive = new QPushButton(tileHost);
  m_btnReceive->setObjectName(QStringLiteral("tile"));
  m_btnReceive->setCursor(Qt::PointingHandCursor);
  m_btnReceive->setMinimumHeight(44);
  m_btnReceive->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
  {
    auto *h = new QHBoxLayout(m_btnReceive);
    h->setContentsMargins(12, 5, 12, 5);
    h->setSpacing(10);
    auto *plaque = new QWidget(m_btnReceive);
    plaque->setObjectName(QStringLiteral("iconPlaque"));
    plaque->setFixedSize(30, 30);
    plaque->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *pkl = new QVBoxLayout(plaque);
    pkl->setContentsMargins(0, 0, 0, 0);
    auto *ic = new QLabel(plaque);
    ic->setPixmap(makeGlyph(QStringLiteral("folder"), QColor(0xE4, 0xFF, 0xFF)).pixmap(18, 18));
    ic->setAlignment(Qt::AlignCenter);
    ic->setAttribute(Qt::WA_TransparentForMouseEvents);
    pkl->addWidget(ic, 0, Qt::AlignCenter);
    h->addWidget(plaque, 0, Qt::AlignVCenter);
    auto *col = new QVBoxLayout;
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(1);
    auto *t = new QLabel(tr("接收位置"), m_btnReceive);
    t->setObjectName(QStringLiteral("tileTitle"));
    t->setAttribute(Qt::WA_TransparentForMouseEvents);
    col->addWidget(t);
    m_receiveSub = new QLabel(tr("默认接收目录"), m_btnReceive);
    m_receiveSub->setObjectName(QStringLiteral("tileSub"));
    m_receiveSub->setAttribute(Qt::WA_TransparentForMouseEvents);
    col->addWidget(m_receiveSub);
    h->addLayout(col, 1);
    auto *ch = new QLabel(m_btnReceive);
    ch->setPixmap(makeGlyph(QStringLiteral("chev"), QColor(0x7F, 0x99, 0xB5)).pixmap(16, 16));
    ch->setFixedSize(18, 18);
    ch->setAttribute(Qt::WA_TransparentForMouseEvents);
    h->addWidget(ch, 0, Qt::AlignVCenter);
  }
  tileCol->addWidget(m_btnReceive);

  // 四格固定 54px + 10px 间距，直接铺在右列：
  // 不套滚动区，靠窗口最小高度兜底，不会出现滚动条和额外的浅色底
 side->addWidget(tileHost, 1);
  body->addWidget(sideWrap, 0);
  // 队列卡不再写死 302：窗口被压矮时让它自己缩，底部的空态提示就不会被状态条盖住。
  // 右列四格是固定高的按钮，给一个刚够用的下限即可（4×48 + 3×8 + 标题行）。
  sideWrap->setMinimumHeight(228);
  sideWrap->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
  queueCard->setMinimumHeight(150);
  queueCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  cl->addLayout(body, 0);

  // ---------------- 底部：只剩同步状态 + 日志 ----------------
  auto *bottom = new QFrame(content);
  bottom->setObjectName(QStringLiteral("bottomBar"));
  auto *bh = new QHBoxLayout(bottom);
  bh->setContentsMargins(14, 6, 10, 6);
  bh->setSpacing(14);
  auto *bDot = new QLabel(QStringLiteral("●"), bottom);
  bDot->setObjectName(QStringLiteral("dotOn"));
  bh->addWidget(bDot);
  auto *bClip = new QLabel(tr("剪贴板同步  开启"), bottom);
  bClip->setObjectName(QStringLiteral("small"));
  bh->addWidget(bClip);
  auto *bEdge = new QLabel(tr("拖到屏幕边缘自动传输  开启"), bottom);
  bEdge->setObjectName(QStringLiteral("small"));
  bh->addWidget(bEdge);
  bh->addStretch(1);
  auto *btnLog = new QPushButton(tr("  日志"), bottom);
  btnLog->setObjectName(QStringLiteral("ghostBtn"));
  btnLog->setIcon(makeGlyph(QStringLiteral("log"), QColor(0x7B, 0xC8, 0xE0)));
  btnLog->setIconSize(QSize(14, 14));
  btnLog->setCursor(Qt::PointingHandCursor);
  bh->addWidget(btnLog);
  cl->addWidget(bottom);

  // 原有按钮的图标也用自绘替换：系统主题图标缺失时同样会变成方块
  ui->btnEditName->setIcon(makeGlyph(QStringLiteral("edit")));
  ui->btnEditName->setIconSize(QSize(15, 15));
  ui->btnConfigureServer->setIcon(makeGlyph(QStringLiteral("gear")));
  ui->btnConfigureServer->setIconSize(QSize(17, 17));
  ui->btnConfigureClient->setIcon(makeGlyph(QStringLiteral("gear")));
  ui->btnConfigureClient->setIconSize(QSize(17, 17));
  ui->btnSaveServerConfig->setIcon(makeGlyph(QStringLiteral("save")));
  ui->btnSaveServerConfig->setIconSize(QSize(17, 17));
  ui->btnRestartCore->setIcon(makeGlyph(QStringLiteral("refresh")));
  ui->btnRestartCore->setIconSize(QSize(17, 17));

  setCentralWidget(page);
  page->show();

  auto refreshReceiveTile = [this] {
    QString dir = Settings::value(QStringLiteral("gui/receiveDir")).toString();
    if (dir.isEmpty())
      dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString def = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString shown =
        (dir.isEmpty() || dir == def) ? tr("默认接收目录") : (QDir(dir).dirName().isEmpty() ? dir : QDir(dir).dirName());
    if (m_receiveSub)
      m_receiveSub->setText(shown);
    m_btnReceive->setToolTip(dir);
  };
  refreshReceiveTile();

  // ---------------- 交互 ----------------
  connect(tileSend.first, &QPushButton::clicked, this, [this] {
    if (m_actionSendFile)
      m_actionSendFile->trigger();
  });

  // 开机自启开关：直接写当前用户的 Run 键，勾上立即生效，无需进设置页
  connect(btnAuto, &QPushButton::toggled, this, [this, btnAuto, setTileDot](bool on) {
    const bool ok = setAutoRunEnabled(on);
    if (!ok) {
      // 写注册表失败（被安全软件拦截等）：把开关还原成真实状态，别骗人
      QSignalBlocker blocker(btnAuto);
      btnAuto->setChecked(isAutoRunEnabled());
    }
    const bool real = btnAuto->isChecked();
    if (m_tileAutoSub)
      m_tileAutoSub->setText(real ? tr("已开启 · 登录后自动运行") : tr("已关闭 · 点一下开启"));
    setTileDot(btnAuto, real);
    appendFileLog(QStringLiteral("autostart: %1 -> %2").arg(on ? "on" : "off", ok ? "ok" : "failed"));
  });

  connect(btnAdd, &QPushButton::clicked, this, [this] {
    if (m_actionSendFile)
      m_actionSendFile->trigger();
  });
  connect(btnListView, &QPushButton::clicked, this, [this] {
    // 走 toggleViewAction，让窗口高度跟着日志一起长，别把底部压掉
    if (m_logDock)
      m_logDock->toggleViewAction()->trigger();
  });
  connect(btnGrid, &QPushButton::clicked, this, [this] {
    QString dir = Settings::value(QStringLiteral("gui/receiveDir")).toString();
    if (dir.isEmpty())
      dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
  });

  connect(btnEdge, &QPushButton::toggled, this, [this, btnEdge, bEdge, setTileDot](bool on) {
    Settings::setValue(QStringLiteral("gui/edgeDrop"), on);
    if (m_tileEdgeSub)
      m_tileEdgeSub->setText(on ? tr("已开启 · 拖到边缘即发出") : tr("已关闭 · 点一下重新启用"));
    setTileDot(btnEdge, on);
    if (bEdge)
      bEdge->setText(on ? tr("拖到屏幕边缘自动传输  开启") : tr("拖到屏幕边缘自动传输  已关闭"));
    if (on) {
      setupEdgeDrop();
    } else {
      if (m_edgeTimer) {
        m_edgeTimer->stop();
        m_edgeTimer->deleteLater();
        m_edgeTimer = nullptr;
      }
      if (m_edgeStrip) {
        m_edgeStrip->hide();
        m_edgeStrip->deleteLater();
        m_edgeStrip = nullptr;
      }
    }
    appendFileLog(QStringLiteral("dashboard: edgeDrop=%1").arg(on ? "on" : "off"));
  });

  connect(m_btnReceive, &QPushButton::clicked, this, [this] {
    QString dir = Settings::value(QStringLiteral("gui/receiveDir")).toString();
    if (dir.isEmpty())
      dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
  });

  connect(btnLog, &QPushButton::clicked, this, [this] {
    // 同上：统一走 toggleViewAction，窗口高度才会为日志让位
    if (m_logDock)
      m_logDock->toggleViewAction()->trigger();
  });

  // ---------------- 队列行 --------------
  auto touchRow = [this](const QString &name) {
    auto *item = m_txRows.value(name);
    if (item)
      return item;

    item = new QListWidgetItem(m_txList);
    auto *row = new QFrame(m_txList);
    row->setObjectName(QStringLiteral("txRow"));
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(14, 10, 14, 10);
    rl->setSpacing(14);

    auto *badge = new QLabel(row);
    badge->setObjectName(QStringLiteral("fileBadge"));
    badge->setFixedSize(46, 46);
    badge->setAlignment(Qt::AlignCenter);
    const auto suffix = QFileInfo(name).suffix().toUpper();
    badge->setText(suffix.isEmpty() ? tr("文件") : suffix.left(4));
    // 按类型给徽标上色：压缩包橙、文档蓝、表格绿、图片紫、PDF 红，其余走默认青
    QColor badgeBg(0x1B, 0x3A, 0x5C), badgeFg(0xBF, 0xE4, 0xFF), badgeBd(0x2B, 0x54, 0x79);
    if (suffix == QLatin1String("ZIP") || suffix == QLatin1String("RAR") || suffix == QLatin1String("7Z") ||
        suffix == QLatin1String("TAR") || suffix == QLatin1String("GZ")) {
      badgeBg = QColor(0x3A, 0x28, 0x10);
      badgeFg = QColor(0xFF, 0xD7, 0x9A);
      badgeBd = QColor(0xE8, 0xA3, 0x3D);
    } else if (suffix.startsWith(QLatin1String("DOC")) || suffix == QLatin1String("RTF") ||
               suffix == QLatin1String("TXT") || suffix == QLatin1String("MD")) {
      badgeBg = QColor(0x14, 0x27, 0x4A);
      badgeFg = QColor(0xB9, 0xD4, 0xFF);
      badgeBd = QColor(0x4A, 0x7B, 0xE0);
    } else if (suffix.startsWith(QLatin1String("XLS")) || suffix == QLatin1String("CSV")) {
      badgeBg = QColor(0x11, 0x2E, 0x22);
      badgeFg = QColor(0xB6, 0xF0, 0xC9);
      badgeBd = QColor(0x3F, 0xA3, 0x6B);
    } else if (suffix == QLatin1String("PNG") || suffix == QLatin1String("JPG") || suffix == QLatin1String("JPEG") ||
               suffix == QLatin1String("GIF") || suffix == QLatin1String("WEBP")) {
      badgeBg = QColor(0x24, 0x18, 0x3C);
      badgeFg = QColor(0xDC, 0xC6, 0xFF);
      badgeBd = QColor(0x9B, 0x6B, 0xD8);
    } else if (suffix == QLatin1String("PDF")) {
      badgeBg = QColor(0x38, 0x16, 0x1C);
      badgeFg = QColor(0xFF, 0xB0, 0xB0);
      badgeBd = QColor(0xD8, 0x48, 0x4F);
    }
    badge->setStyleSheet(QStringLiteral("background:rgba(%1,%2,%3,0.85);color:%4;"
                                        "border:1px solid %5;border-radius:11px;font-size:12px;font-weight:700;")
                             .arg(badgeBg.red())
                             .arg(badgeBg.green())
                             .arg(badgeBg.blue())
                             .arg(badgeFg.name())
                             .arg(badgeBd.name()));
    rl->addWidget(badge);

    auto *mid = new QVBoxLayout;
    mid->setSpacing(4);
    auto *title = new QLabel(name, row);
    title->setObjectName(QStringLiteral("txName"));
    title->setToolTip(name);
    mid->addWidget(title);
    auto *sizeText = new QLabel(tr("等待中"), row);
    sizeText->setObjectName(QStringLiteral("txSize"));
    mid->addWidget(sizeText);
    auto *bar = new QProgressBar(row);
    bar->setRange(0, 100);
    bar->setValue(0);
    bar->setTextVisible(false);
    mid->addWidget(bar);
    rl->addLayout(mid, 1);

    auto *right = new QVBoxLayout;
    right->setSpacing(4);
    auto *pct = new QLabel(QStringLiteral("0%"), row);
    pct->setObjectName(QStringLiteral("txPct"));
    right->addWidget(pct, 0, Qt::AlignRight);
    auto *status = new QLabel(tr("等待中"), row);
    status->setObjectName(QStringLiteral("chipMuted"));
    right->addWidget(status, 0, Qt::AlignRight);
    rl->addLayout(right);

    item->setSizeHint(QSize(0, 84));
    m_txList->setItemWidget(item, row);
    m_txRows.insert(name, item);
    m_txBars.insert(name, bar);
    m_txStatus.insert(name, status);
    m_txPct.insert(name, pct);
    m_txSizes.insert(name, sizeText);
    m_queueEmpty->hide();
    m_queueCount->setText(tr("%1 项").arg(m_txRows.size()));
    return item;
  };

  // 队列行统一的小工具：人类可读体积 + 状态胶囊配色 + 完成后进度条转绿
  auto humanSize = [](qint64 bytes) {
    constexpr double kb = 1024.0;
    if (bytes < 1024)
      return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024LL * 1024)
      return QStringLiteral("%1 KB").arg(bytes / kb, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
      return QStringLiteral("%1 MB").arg(bytes / (kb * kb), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (kb * kb * kb), 0, 'f', 2);
  };
  enum TxChip { ChipWait, ChipRun, ChipDone, ChipFail };
  auto paintChip = [](QLabel *chip, TxChip kind) {
    QString bg, fg, bd;
    switch (kind) {
    case ChipRun:
      bg = QStringLiteral("#0F3546");
      fg = QStringLiteral("#8FF0FF");
      bd = QStringLiteral("#2FD8C5");
      break;
    case ChipDone:
      bg = QStringLiteral("#0E3B32");
      fg = QStringLiteral("#7BF3C0");
      bd = QStringLiteral("#31E1A6");
      break;
    case ChipFail:
      bg = QStringLiteral("#3A1620");
      fg = QStringLiteral("#FFA0A0");
      bd = QStringLiteral("#D8484F");
      break;
    default:
      bg = QStringLiteral("#182F4C");
      fg = QStringLiteral("#A9C1DA");
      bd = QStringLiteral("#2A4A6E");
      break;
    }
    chip->setStyleSheet(QStringLiteral("background:%1;color:%2;border:1px solid %3;"
                                       "border-radius:10px;padding:3px 12px;font-size:11px;")
                            .arg(bg, fg, bd));
  };
  auto paintPct = [](QLabel *pct, TxChip kind) {
    const auto color = kind == ChipDone ? QStringLiteral("#31E1A6")
        : kind == ChipFail            ? QStringLiteral("#FF7A7A")
                                      : QStringLiteral("#8FF0FF");
    pct->setStyleSheet(QStringLiteral("color:%1;").arg(color));
  };
  auto paintBar = [](QProgressBar *bar, bool done) {
    bar->setStyleSheet(done ? QStringLiteral("QProgressBar::chunk{background:#31E1A6;border-radius:3px;}")
                            : QString());
  };

  connect(&m_fileTransfer, &FileTransfer::sendProgress, this,
          [this, touchRow, humanSize, paintChip, paintPct, paintBar](const QString &name, qint64 sent, qint64 total) {
            touchRow(name);
            const int pct = total > 0 ? int((sent * 100) / total) : 0;
            if (auto *bar = m_txBars.value(name))
              bar->setValue(pct);
            if (auto *p = m_txPct.value(name)) {
              p->setText(tr("%1%").arg(pct));
              paintPct(p, ChipRun);
            }
            if (auto *s = m_txSizes.value(name))
              s->setText(total > 0 ? tr("%1 / %2").arg(humanSize(sent), humanSize(total)) : tr("发送中"));
            if (auto *st = m_txStatus.value(name)) {
              st->setText(tr("发送中"));
              paintChip(st, ChipRun);
            }
            if (auto *bar2 = m_txBars.value(name))
              paintBar(bar2, false);
            if (m_peerLast)
              m_peerLast->setText(name);
          });
  connect(&m_fileTransfer, &FileTransfer::sendFinished, this,
          [this, paintChip, paintPct, paintBar](bool ok, const QString &msg) {
            if (auto *st = m_txStatus.value(msg)) {
              st->setText(ok ? tr("已完成") : tr("失败"));
              paintChip(st, ok ? ChipDone : ChipFail);
            }
            if (auto *p = m_txPct.value(msg)) {
              p->setText(ok ? QStringLiteral("100%") : QStringLiteral("0%"));
              paintPct(p, ok ? ChipDone : ChipFail);
            }
            if (auto *bar = m_txBars.value(msg)) {
              bar->setValue(ok ? 100 : bar->value());
              paintBar(bar, ok);
            }
            if (auto *s = m_txSizes.value(msg)) {
              const auto parts = s->text().split(QStringLiteral(" / "));
              if (ok && parts.size() == 2)
                s->setText(QStringLiteral("%1 / %1").arg(parts.at(1)));
            }
            if (m_peerLast)
              m_peerLast->setText(msg);
          });
  connect(&m_fileTransfer, &FileTransfer::receiveFinished, this,
          [this, humanSize, touchRow, paintChip, paintPct, paintBar](const QString &path) {
            const QString name = QFileInfo(path).fileName();
            touchRow(name);
            if (auto *bar = m_txBars.value(name)) {
              bar->setValue(100);
              paintBar(bar, true);
            }
            if (auto *p = m_txPct.value(name)) {
              p->setText(QStringLiteral("100%"));
              paintPct(p, ChipDone);
            }
            if (auto *st = m_txStatus.value(name)) {
              st->setText(tr("已接收"));
              paintChip(st, ChipDone);
            }
            if (auto *s = m_txSizes.value(name)) {
              const auto info = QFileInfo(path);
              s->setText(info.exists() ? humanSize(info.size()) : tr("已接收"));
            }
          });

  // ---------------- 状态轮询 --------------
  auto meter = std::make_shared<dash::SysMeter>();
  auto *peerTimer = new QTimer(this);
  connect(peerTimer, &QTimer::timeout, this, [this, startedAt, meter, refreshReceiveTile] {
    const QDateTime now = QDateTime::currentDateTime();
    if (m_clock)
      m_clock->setText(now.toString(QStringLiteral("HH:mm")) + QStringLiteral("     ") + now.toString(QStringLiteral("yyyy/M/d")));

    const qint64 upSecs = startedAt.secsTo(now);
    if (m_uptime)
      m_uptime->setText(upSecs < 60 ? tr("刚刚")
                        : (upSecs < 3600 ? tr("%1 分钟").arg(upSecs / 60)
                                         : tr("%1 小时 %2 分").arg(upSecs / 3600).arg((upSecs % 3600) / 60)));

    const auto sample = meter->poll();
    if (m_net)
      m_net->setText(sample.mbs < 0 ? tr("—") : tr("%1 MB/s").arg(sample.mbs, 0, 'f', 2));
    if (m_cpu)
      m_cpu->setText(sample.cpu < 0 ? tr("—") : tr("%1% / %2%").arg(sample.cpu).arg(sample.mem));

    const bool clientMode = m_coreProcess.mode() == CoreMode::Client;
    if (m_localChip)
      m_localChip->setText(clientMode ? tr("客户端") : tr("服务器"));
    if (m_peerChip)
      m_peerChip->setText(clientMode ? tr("服务器") : tr("客户端"));

    // 服务器/客户端统一用 netstat 看本机 core 端口上的 ESTABLISHED 连接。
    // 之前客户端用 TCP 探活，只能证明「服务器在监听」；客户端断开后只要服务器 core
    // 还活着，探活照样成功，客户端就一直误报「在线」。改成查 ESTABLISHED 后两端口径一致：
    // 服务器看「本机 24800 → 对端」，客户端看「本机任意端口 → 对端 24800」。
    if (++m_netTick >= 2) {
      m_netTick = 0;
      if (m_netProc != nullptr && m_netProc->state() != QProcess::NotRunning) {
        // 上一轮还没跑完，跳过
      } else {
        if (m_netProc == nullptr) {
          m_netProc = new QProcess(this);
          connect(m_netProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                  [this](int, QProcess::ExitStatus) {
                    const QString out = QString::fromLocal8Bit(m_netProc->readAllStandardOutput());
                    const int port = Settings::value(Settings::Core::Port).toInt();
                    const bool clientMode = m_coreProcess.mode() == CoreMode::Client;
                    const auto lines = out.split(QLatin1Char('\n'));
                    if (clientMode) {
                      // 客户端：本机任意端口 → 对端 24800，ESTABLISHED 才算真连上
                      const QRegularExpression rx(QStringLiteral("TCP\\s+\\S+:\\d+\\s+(\\d{1,3}(?:\\.\\d{1,3}){3}):%1\\s+ESTABLISHED")
                                                      .arg(port));
                      bool linked = false;
                      for (const QString &ln : lines) {
                        if (rx.match(ln).hasMatch()) {
                          linked = true;
                          break;
                        }
                      }
                      m_peerReachable = linked;
                    } else {
                      // 服务器：本机 24800 → 对端 IP，ESTABLISHED
                      const QRegularExpression rx(QStringLiteral("TCP\\s+\\S+:%1\\s+(\\d{1,3}(?:\\.\\d{1,3}){3}):\\d+\\s+ESTABLISHED")
                                                      .arg(port));
                      QString found;
                      for (const QString &ln : lines) {
                        const auto m2 = rx.match(ln);
                        if (m2.hasMatch()) {
                          found = m2.captured(1);
                          break;
                        }
                      }
                      m_serverPeerIp = found;
                    }
                  });
        }
        m_netProc->start(QStringLiteral("netstat"), {QStringLiteral("-ano")});
      }
    }

    QString host;
    if (clientMode)
      host = ui->cbHostname->currentText().trimmed();
    else
      host = m_serverPeerIp.isEmpty()
                 ? (m_lastServerClientIp.isEmpty() ? m_detectedPeerHost : m_lastServerClientIp)
                 : m_serverPeerIp;

    // 客户端：连接地址为空时直接判离线（netstat 也查不到）
    if (clientMode && host.isEmpty()) {
      m_peerReachable = false;
    }

    const bool linked = clientMode ? (!host.isEmpty() && m_peerReachable) : !m_serverPeerIp.isEmpty();

    // 对端卡三格：运行时长按本次连接已持续算；网络流量用本机网卡实时速率
    // （局域网就是这一条链路）；处理器/内存对端不上报，保持「—」，不编造。
    if (linked) {
      if (m_peerLinkedMs == 0)
        m_peerLinkedMs = now.toMSecsSinceEpoch();
    } else {
      m_peerLinkedMs = 0;
    }
    if (m_peerUptime) {
      if (m_peerLinkedMs == 0) {
        m_peerUptime->setText(tr("—"));
      } else {
        const qint64 psecs = (now.toMSecsSinceEpoch() - m_peerLinkedMs) / 1000;
        m_peerUptime->setText(psecs < 60 ? tr("刚刚")
                            : (psecs < 3600 ? tr("%1 分钟").arg(psecs / 60)
                                            : tr("%1 小时 %2 分").arg(psecs / 3600).arg((psecs % 3600) / 60)));
      }
    }
    if (m_peerNet)
      m_peerNet->setText(linked && sample.mbs >= 0 ? tr("%1 MB/s").arg(sample.mbs, 0, 'f', 2) : tr("—"));
    if (m_peerCpu) {
      if (!linked)
        m_peerCpu->setText(tr("—"));
      else {
        const bool lan = host.startsWith(QStringLiteral("192.168.")) || host.startsWith(QStringLiteral("10.")) ||
                         host.startsWith(QStringLiteral("172."));
        m_peerCpu->setText(lan ? tr("局域网") : tr("跨网络"));
      }
    }
    if (host.isEmpty()) {
      m_peerName->setText(tr("等待连接"));
      m_peerIp->setText(tr("未发现设备"));
      if (m_linkState)
        m_linkState->setText(tr("空闲"));
      if (m_arcLatency)
        m_arcLatency->setText(tr("离线"));
      if (m_peerStatus)
        m_peerStatus->setText(tr("离线"));
      if (m_peerLink)
        m_peerLink->setText(tr("—"));
      if (m_peerOs)
        m_peerOs->setText(tr("待识别"));
      if (m_peerDot)
        m_peerDot->setStyleSheet(QStringLiteral("color:#5F7691;"));
    } else {
      m_peerName->setText(host);
      m_peerIp->setText(linked ? tr("已接入") : tr("已发现 · 未接入"));
      if (m_linkState)
        m_linkState->setText(linked ? tr("在线") : tr("待接入"));
      if (m_arcLatency)
        m_arcLatency->setText(linked ? tr("局域网") : tr("离线"));
      if (m_peerStatus)
        m_peerStatus->setText(linked ? tr("已连接") : tr("待接入"));
      if (m_peerLink)
        m_peerLink->setText(linked ? tr("局域网") : tr("—"));
      if (m_peerOs)
        m_peerOs->setText(linked ? tr("已接入") : tr("待识别"));
      if (m_peerDot)
        m_peerDot->setStyleSheet(linked ? QStringLiteral("color:#31E1A6;") : QStringLiteral("color:#F0B860;"));
    }
    refreshReceiveTile();
  });
  peerTimer->start(1500);

  appendFileLog(QStringLiteral("dashboard: 深色仪表盘 V3 已加载"));
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
  // 无边框窗口：边缘 6px 交给系统做缩放，比自己算命中稳，且保留原生的贴边与最大化行为
  if ((eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") && !isMaximized()) {
    auto *msg = static_cast<MSG *>(message);
    if (msg != nullptr && msg->message == WM_NCHITTEST) {
      const QPoint pos = QCursor::pos();
      const QRect g = frameGeometry();
      const int b = 6;
      const bool left = pos.x() >= g.left() && pos.x() < g.left() + b;
      const bool right = pos.x() <= g.right() && pos.x() > g.right() - b;
      const bool top = pos.y() >= g.top() && pos.y() < g.top() + b;
      const bool bottom = pos.y() <= g.bottom() && pos.y() > g.bottom() - b;
      if (top && left) {
        *result = HTTOPLEFT;
        return true;
      }
      if (top && right) {
        *result = HTTOPRIGHT;
        return true;
      }
      if (bottom && left) {
        *result = HTBOTTOMLEFT;
        return true;
      }
      if (bottom && right) {
        *result = HTBOTTOMRIGHT;
        return true;
      }
      if (left) {
        *result = HTLEFT;
        return true;
      }
      if (right) {
        *result = HTRIGHT;
        return true;
      }
      if (top) {
        *result = HTTOP;
        return true;
      }
      if (bottom) {
        *result = HTBOTTOM;
        return true;
      }
    }
  }
#endif
  return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::setupEdgeDrop()
{
#ifdef Q_OS_WIN
  // V2.7：屏幕上不存在任何可见的“投放带”窗口。
  // 只用一条 2 像素宽、全透明的接收面（平时隐藏、按住左键时才贴边）+ 一个后台选区识别兜底，
  // 两条路都指向同一件事：鼠标顶到屏幕边那一瞬，把正在拖的文件发给对端。
  if (m_edgeTimer)
    return;

  const bool enabled = Settings::value(QStringLiteral("gui/edgeDrop")).isValid()
                           ? Settings::value(QStringLiteral("gui/edgeDrop")).toBool()
                           : true;
  if (!enabled)
    return;

  m_lastDropSentMs = 0;
  m_lastDropSentPaths.clear();

  auto sendPaths = [this](const QStringList &paths, const QString &reason) {
    if (paths.isEmpty())
      return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (paths == m_lastDropSentPaths && now - m_lastDropSentMs < 1500) {
      appendFileLog(QStringLiteral("cross-drop: 忽略重复触发（%1）").arg(reason));
      return;
    }
    m_lastDropSentPaths = paths;
    m_lastDropSentMs = now;

    QStringList names;
    for (const auto &p : paths)
      names << QFileInfo(p).fileName();
    appendFileLog(
        QStringLiteral("cross-drop: 发送 %1 项 %2（%3）").arg(paths.size()).arg(names.join(QStringLiteral(", "))).arg(reason)
    );

    const auto host = transferPeerHostNoPrompt();
    if (host.isEmpty()) {
      m_pendingClipPaths = paths;
      m_logDock->appendLine(tr("[文件] 收到 %1 项，正在找对端电脑…").arg(paths.size()));
      appendFileLog(QStringLiteral("cross-drop: 没有对端地址，转去自动探测"));
      runDiscovery();
      return;
    }
    m_logDock->appendLine(tr("[文件] 跨屏拖动 %1 项 → %2").arg(paths.size()).arg(host));
    m_fileTransfer.sendFiles(paths, host, FileTransfer::kDefaultPort, false, true);
  };

  if (m_edgeStrip == nullptr) {
    m_edgeStrip = new EdgeDropStrip(nullptr);
    connect(m_edgeStrip, &EdgeDropStrip::logLine, this, [this](const QString &text) { appendFileLog(text); });
    connect(m_edgeStrip, &EdgeDropStrip::filesDropped, this, [this, sendPaths](const QStringList &paths, bool autoSend) {
      sendPaths(paths, autoSend ? QStringLiteral("边缘自动发送") : QStringLiteral("边缘松手投放"));
    });
  }

  m_edgeTimer = new QTimer(this);
  m_edgeTimer->setInterval(25);
  connect(m_edgeTimer, &QTimer::timeout, this, [this, sendPaths] {
    const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const QPoint pos = QCursor::pos();

    if (!down) {
      if (m_edgeStrip != nullptr && m_edgeStrip->isVisible())
        m_edgeStrip->dismiss();
      if (m_dragHeld) {
        m_dragHeld = false;
        m_dragArmed = false;
        m_dragDone = false;
        m_dragPaths.clear();
      }
      return;
    }

    // 按住左键期间，透明接收面贴到最近的屏幕边（看不见，只负责接 OLE 数据）
    if (m_edgeStrip != nullptr)
      m_edgeStrip->showNearCursor(pos);

    if (!m_dragHeld) {
      m_dragHeld = true;
      m_dragDone = false;
      m_dragArmed = false;
      m_dragPressPos = pos;
      m_dragPaths = selectedPathsAtPoint(pos);
      appendFileLog(
          QStringLiteral("cross-drop: 按下 %1,%2 识别到 %3 项%4")
              .arg(pos.x())
              .arg(pos.y())
              .arg(m_dragPaths.size())
              .arg(pressedOnSelectedItem(pos) ? QStringLiteral("（压在图标上）") : QStringLiteral("（未压在图标上）"))
      );
      return;
    }

    if (m_dragDone)
      return;

    const int dx = qAbs(pos.x() - m_dragPressPos.x());
    const int dy = qAbs(pos.y() - m_dragPressPos.y());
    const int threshold = qMax(8, GetSystemMetrics(SM_CXDRAG));

    if (!m_dragArmed) {
      // 按下那一刻 explorer 的选中有时还没生效（桌面上尤其明显），
      // 拖动超过阈值后用按下点再抓一次，抓到了就照常武装，别把这次拖拽判死。
      if (m_dragPaths.isEmpty() && (dx > threshold || dy > threshold)) {
        m_dragPaths = selectedPathsAtPoint(m_dragPressPos);
        if (!m_dragPaths.isEmpty())
          appendFileLog(QStringLiteral("cross-drop: 补抓 %1 项（按下时没抓到）").arg(m_dragPaths.size()));
      }
      if (!m_dragPaths.isEmpty() && (dx > threshold || dy > threshold))
        m_dragArmed = true;
      if (!m_dragArmed)
        return;
    }

    QRect geo;
    for (const QScreen *screen : QGuiApplication::screens())
      geo = geo.isNull() ? screen->geometry() : geo.united(screen->geometry());
    const bool atEdge = geo.isValid() && (pos.x() >= geo.right() - 1 || pos.x() <= geo.left() + 1 ||
                                          pos.y() >= geo.bottom() - 1 || pos.y() <= geo.top() + 1);
    if (atEdge) {
      m_dragDone = true;
      appendFileLog(QStringLiteral("cross-drop: 触到屏幕边 %1,%2 立刻发送").arg(pos.x()).arg(pos.y()));
      sendPaths(m_dragPaths, QStringLiteral("选区识别兜底"));
    }
  });
  m_edgeTimer->start();
#endif
}

void MainWindow::runDiscovery()
{
  if (!m_discovery || !m_discovery->isEnabled())
    return;
  m_logDock->appendLine(tr("[发现] 正在局域网里搜索服务器…"));
  m_discovery->probe();
}

void MainWindow::onDiscoveryFinished(const QStringList &ips, const QStringList &names)
{
  m_discoveredIps = ips;

  // 有等待发送的复制内容，找到对端就补发
  if (!m_pendingClipPaths.isEmpty()) {
    const auto pending = m_pendingClipPaths;
    m_pendingClipPaths.clear();
    if (!ips.isEmpty()) {
      m_logDock->appendLine(tr("[文件] 找到对端 %1，补发 %2 项").arg(ips.first()).arg(pending.size()));
      m_fileTransfer.sendFiles(pending, ips.first(), FileTransfer::kDefaultPort, false, true);
      return;
    }
  }

  if (ips.isEmpty()) {
    m_logDock->appendLine(tr("[发现] 没有找到局域网里的服务器"));
    return;
  }

  QStringList labelled;
  for (int i = 0; i < ips.size(); ++i)
    labelled << (i < names.size() && !names.at(i).isEmpty() ? QStringLiteral("%1(%2)").arg(names.at(i), ips.at(i)) : ips.at(i));
  m_logDock->appendLine(tr("[发现] 找到 %1 台服务器：%2").arg(ips.size()).arg(labelled.join(QStringLiteral("、"))));

  if (m_coreProcess.mode() != CoreMode::Client)
    return;

  if (ui && ui->cbHostname->currentText().trimmed().isEmpty()) {
    ui->cbHostname->setCurrentText(ips.first());
    Settings::setValue(Settings::Client::RemoteHost, ips.first());
    m_logDock->appendLine(tr("[发现] 已自动填入服务器地址 %1").arg(ips.first()));
  }
}

QString MainWindow::transferPeerHostNoPrompt()
{
  if (m_coreProcess.mode() == CoreMode::Client) {
    const auto host = Settings::value(Settings::Client::RemoteHost).toString().trimmed();
    if (!host.isEmpty())
      return host;
    if (ui && !ui->cbHostname->currentText().trimmed().isEmpty())
      return ui->cbHostname->currentText().trimmed();
  }

  const auto detected = detectPeerIpFromCore();
  if (!detected.isEmpty()) {
    m_detectedPeerHost = detected;
    return detected;
  }

  if (!m_discoveredIps.isEmpty())
    return m_discoveredIps.first();
  if (!m_lastServerClientIp.isEmpty())
    return m_lastServerClientIp;
  if (!m_detectedPeerHost.isEmpty())
    return m_detectedPeerHost;
  return QString();
}

QString MainWindow::transferPeerHost()
{
  const auto host = transferPeerHostNoPrompt();
  if (!host.isEmpty())
    return host;

  bool ok = false;
  const auto input = QInputDialog::getText(
                          this, tr("发送文件"), tr("暂时识别不到对方电脑，请填写 IP 地址："), QLineEdit::Normal,
                          m_detectedPeerHost, &ok
                      )
                         .trimmed();
  if (ok && !input.isEmpty()) {
    m_detectedPeerHost = input;
    return input;
  }
  return QString();
}

void MainWindow::onClipboardFilesCopied(const QStringList &paths)
{
  const auto host = transferPeerHostNoPrompt();
  if (host.isEmpty()) {
    if (m_discovery && m_discovery->isEnabled()) {
      // 先自动找一次服务器，找到后自动补发
      m_pendingClipPaths = paths;
      m_logDock->appendLine(tr("[文件] 本机复制了 %1 项，正在搜索局域网内的对端…").arg(paths.size()));
      runDiscovery();
      return;
    }
    m_logDock->appendLine(tr("[文件] 检测到复制了 %1 项，但当前没有可用的对端连接，未自动发送。").arg(paths.size()));
    return;
  }

  // 不要把我们自己接收目录里的东西再传回去
  const QString receiveDir = QDir(FileTransfer::receiveDir()).absolutePath();
  for (const auto &path : paths) {
    if (QFileInfo(path).absoluteFilePath().startsWith(receiveDir + QLatin1Char('/')))
      return;
  }

  m_logDock->appendLine(tr("[文件] 检测到复制 %1 项，正在自动发送到 %2…").arg(paths.size()).arg(host));
  m_fileTransfer.sendFiles(paths, host, FileTransfer::kDefaultPort, true);
}

void MainWindow::sendFileToPeer(const QStringList &paths, bool forClipboard)
{
  auto files = paths;
  if (files.isEmpty()) {
    files = QFileDialog::getOpenFileNames(this, tr("选择要发送的文件"), QDir::homePath());
    if (files.isEmpty())
      return;
  }

  const auto host = transferPeerHost();
  if (host.isEmpty())
    return;

  if (!m_fileTransfer.isListening()) {
    QMessageBox::warning(
        this, kAppName, tr("本机文件接收服务未启动（端口 %1 可能被占用），但仍会尝试发送。").arg(FileTransfer::kDefaultPort)
    );
  }

  m_logDock->appendLine(tr("[文件] 正在发送 %1 项到 %2…").arg(files.size()).arg(host));
  m_fileTransfer.sendFiles(files, host, FileTransfer::kDefaultPort, forClipboard);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
  if (event->mimeData()->hasUrls())
    event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
  QStringList paths;
  for (const auto &url : event->mimeData()->urls()) {
    if (url.isLocalFile())
      paths << url.toLocalFile();
  }
  if (!paths.isEmpty()) {
    event->acceptProposedAction();
    sendFileToPeer(paths);
  }
}

void MainWindow::handleUnrecognisedClient(const QString &clientName)
{
  if (m_ignoredClients.contains(clientName)) {
    qDebug("ignoring %s:", qPrintable(clientName));
    return;
  }

  if (m_newClientPromptShowing || m_serverConfigDialogVisible)
    return;

  if (Settings::value(Settings::Server::ExternalConfig).toBool())
    return;

  if (m_serverConfig.isFull() || m_serverConfig.computerExists(clientName))
    return;

  m_newClientPromptShowing = true;

  showAndActivate();

  if (deskflow::gui::messages::showNewClientPrompt(this, clientName)) {
    serverConnectionConfigureClient(clientName);
  } else {
    m_ignoredClients.insert(clientName);
  }

  m_newClientPromptShowing = false;
}

void MainWindow::handleConnectionRefused(deskflow::core::ConnectionRefusal reason)
{
  const bool versionTooOld = (reason == deskflow::core::ConnectionRefusal::ClientVersionTooOld);
  if (reason != deskflow::core::ConnectionRefusal::AlreadyConnected && !versionTooOld)
    return;

  if (!isVisible() || m_clientErrorVisible)
    return;

  m_clientErrorVisible = true;
  showAndActivate();

  if (versionTooOld) {
    // 握手版本门禁拒绝（AC-09/10）：IPC 只携带 reason，两个版本号本地渲染；
    // 三类拒绝原因合并为一段可读引导，避免出现空白/原始错误码/英文异常栈。
    const QString current = QString::fromUtf8(kVersion);
    const QString minimum = QString::fromUtf8(deskflow::kMinSupportedClientVersion);
    qWarning().noquote() << QStringLiteral("client version refused by server: current %1, minSupported %2")
                                .arg(current, minimum);
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QStringLiteral("客户端版本不兼容"));
    box.setText(
        QStringLiteral(
            "<p><b>当前客户端版本：</b>%1</p>"
            "<p><b>服务端要求最低版本：</b>%2</p>"
            "<p><b>请升级客户端后重试。</b></p>"
            "<p>可能原因：未报告版本信息 / 版本信息格式错误 / 当前版本低于服务端要求。</p>")
            .arg(current, minimum)
    );
    box.setStyleSheet(darkMessageBoxStyle());
    box.exec();
  } else {
    const auto address = Settings::value(Settings::Client::RemoteHost).toString();
    QMessageBox::warning(
        this, tr("%1 Connection Error").arg(kAppName),
        tr("<p>Failed to connect to the server '%1'.</p>"
           "<p>A Client with your name is already connected to the server.</p>"
           "Please ensure that you're using a unique name and that only a "
           "single instance of the client process is running.</p>")
            .arg(address)
    );
  }

  m_clientErrorVisible = false;
}

void MainWindow::handleMissingKeyboardLayouts(const QString &layouts)
{
  if (Settings::value(Settings::Gui::IgnoreMissingKeyboardLayouts).toBool())
    return;

  QMessageBox msgBox(this);
  msgBox.setIcon(QMessageBox::Warning);
  msgBox.setWindowTitle(tr("缺少键盘布局"));
  msgBox.setText(tr("<p>键盘布局同步要求两台电脑装有相同布局。"
                    "对端电脑有以下布局，本机尚未安装：</p>"
                    "<p><b>%1</b></p>"
                    "<p>安装后即可支持这些布局。</p>")
                     .arg(layouts));

  auto *checkBox = new QCheckBox(tr("以后不再提示"), &msgBox);
  msgBox.setCheckBox(checkBox);
  msgBox.exec();

  if (checkBox->isChecked()) {
    Settings::setValue(Settings::Gui::IgnoreMissingKeyboardLayouts, true);
  }
}

void MainWindow::handlePeerFingerprint(const QString &fingerprint)
{
  const auto sha256Text = QString(fingerprint).remove(':');
  const Fingerprint sha256 = {QCryptographicHash::Sha256, QByteArray::fromHex(sha256Text.toLatin1())};

  const bool isClient = m_coreProcess.mode() == CoreMode::Client;
  if ((isClient && m_checkedServers.contains(sha256Text)) || (!isClient && m_checkedClients.contains(sha256Text))) {
    qDebug("ignoring fingerprint, already handled");
    return;
  }

  FingerprintDatabase db;
  db.read(trustedFingerprintDatabase());

  if (db.isTrusted(sha256)) {
    qDebug("fingerprint is trusted");
    return;
  }

  if (isClient) {
    m_checkedServers.append(sha256Text);
    m_coreProcess.stop();
  } else {
    m_checkedClients.append(sha256Text);
  }

  auto mode = isClient ? FingerprintDialogMode::Client : FingerprintDialogMode::Server;
  FingerprintDialog fingerprintDialog(this, m_fingerprint, mode, sha256);

  if (fingerprintDialog.exec() == QDialog::Accepted) {
    db.addTrusted(sha256);
    if (!db.write(trustedFingerprintDatabase())) {
      qCritical().noquote() << "unable to write fingerprint to db:" << trustedFingerprintDatabase();
      m_coreProcess.stop();
      return;
    }
    if (isClient) {
      m_checkedServers.removeAll(sha256Text);
      m_coreProcess.start();
    } else {
      m_checkedClients.removeAll(sha256Text);
    }
  }
}

bool MainWindow::maybeHideToTray()
{
  if (!Settings::value(Settings::Gui::CloseToTray).toBool()) {
    return false;
  }

  // Never hide into nothing: with no visible tray icon the window could never
  // be restored, leaving an invisible process behind.
  if (m_trayIcon == nullptr || !m_trayIcon->isVisible()) {
    return false;
  }

  if (Settings::value(Settings::Gui::CloseReminder).toBool()) {
    messages::showCloseReminder(this);
    Settings::setValue(Settings::Gui::CloseReminder, false);
  }
  Settings::setValue(Settings::Gui::WindowGeometry, windowGeometryForSave());
  qDebug() << "hiding to tray";
  hide();
  return true;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
  // 自绘标题栏的关闭按钮走的是 close()，spontaneous 为 false；
  // 旧代码只对 spontaneous 做「收进托盘」，所以点 × 会直接退出进程。
  if (!m_forceQuit && maybeHideToTray()) {
    event->ignore();
    return;
  }

  if (m_saveOnExit) {
    Settings::setValue(Settings::Gui::WindowGeometry, windowGeometryForSave());
    Settings::setValue(Settings::Gui::AutoStartCore, m_coreProcess.isStarted());
  }
  qDebug() << "quitting application";

  // any connected dock view acitons will be triggered
  // disconnect them before accepting the event
  disconnect(m_logDock->toggleViewAction(), &QAction::toggled, nullptr, nullptr);

  event->accept();
  QApplication::quit();
}

void MainWindow::showTickerMessage(const QString &text)
{
  if (!m_tickerBar || !m_tickerLabel || !m_tickerTimer || text.trimmed().isEmpty())
    return;
  m_tickerQueue.append(text);
  if (!m_tickerTimer->isActive()) {
    const QString msg = m_tickerQueue.takeFirst();
    m_tickerLabel->setText(msg);
    m_tickerLabel->adjustSize();
    m_tickerX = m_tickerBar->width();
    m_tickerLabel->move(m_tickerX, (m_tickerBar->height() - m_tickerLabel->height()) / 2);
    m_tickerBar->show();
    m_tickerTimer->start(30);
  }
}

void MainWindow::tickTicker()
{
  if (!m_tickerBar || !m_tickerLabel)
    return;
  m_tickerX -= 2;
  m_tickerLabel->move(m_tickerX, (m_tickerBar->height() - m_tickerLabel->height()) / 2);
  if (m_tickerX + m_tickerLabel->width() >= 6)
    return;
  if (m_tickerQueue.isEmpty()) {
    m_tickerTimer->stop();
    m_tickerBar->hide();
    return;
  }
  const QString msg = m_tickerQueue.takeFirst();
  m_tickerLabel->setText(msg);
  m_tickerLabel->adjustSize();
  m_tickerX = m_tickerBar->width();
  m_tickerLabel->move(m_tickerX, (m_tickerBar->height() - m_tickerLabel->height()) / 2);
}

void MainWindow::showFirstConnectedMessage()
{
  // 不再弹模态窗口：每次连接成功都通过界面内滚动提示条告知，不打断操作
  const bool isServer = (m_coreProcess.mode() == CoreMode::Server);
  const QString detail = isServer
      ? QStringLiteral("已连接成功：对端电脑已接入，现在可以跨屏操作、复制粘贴文字和文件。")
      : QStringLiteral("已连接成功：已接入主控电脑，现在可以跨屏操作、复制粘贴文字和文件。");
  showTickerMessage(QStringLiteral("✓ ") + detail);
}

void MainWindow::updateStatus()
{
  using enum ProcessState;
  const auto connection = m_coreProcess.connectionState();
  const auto process = m_coreProcess.processState();
  const bool isServer = (m_coreProcess.mode() == CoreMode::Server);
  if (process == Stopped || process == Started) {
    updateNetworkInfo();
    ui->btnEditName->setVisible(process == Stopped);
  }
  m_statusBar->setStatus(connection, process, isServer);
}

void MainWindow::coreProcessStateChanged(ProcessState state)
{
  using enum ProcessState;
  updateStatus();
  if (state == Started) {
    qDebug() << "recording that core has started";
    Settings::setValue(Settings::Gui::AutoStartCore, true);
    if (m_coreProcess.mode() == CoreMode::Server &&
        !Settings::value(Settings::Gui::ShownServerFirstStartMessage).toBool()) {
      qDebug() << "starting core server for first time";
      showTickerMessage(QStringLiteral("✓ 服务端已启动，等待对端电脑接入…"));
      Settings::setValue(Settings::Gui::ShownServerFirstStartMessage, true);
    }
  }

  if (state == Started || state == Starting || state == RetryPending) {
    ui->btnRestartCore->setEnabled(true);
    m_actionStartCore->setVisible(false);
    m_actionRestartCore->setVisible(true);
    m_actionStopCore->setEnabled(true);

    if (state == Starting) {
      saveSettings();
    }
  } else {
    ui->btnRestartCore->setEnabled(false);
    m_actionStartCore->setVisible(true);
    m_actionRestartCore->setVisible(false);
    m_actionStopCore->setEnabled(false);
  }
  // 按钮点击统一由 onToggleCoreClicked() 按 processState 分派，
  // 不再靠 connect/disconnect 切换 clicked 的接收者（旧写法在状态切换遗漏时会永远停在 startCore）。
  updateModeControlLabels();
}

void MainWindow::coreConnectionStateChanged(ConnectionState state)
{
  qDebug() << "core connection state changed:" << static_cast<int>(state);

  updateStatus();

  // always assume connection is not secure when connection changes
  // to anything except connected. the only way the padlock shows is
  // when the correct TLS version string is detected.
  if (state != ConnectionState::Connected) {
    secureSocket(false);
  } else {
    if (m_coreProcess.mode() == CoreMode::Client) {
      if (const auto host = ui->cbHostname->currentText(); !host.isEmpty()) {
        QStringList recentHosts = Settings::value(Settings::Client::RecentRemoteHosts).toStringList();
        if (recentHosts.isEmpty() || recentHosts.first() != host) {
          recentHosts.removeAll(host);
          recentHosts.prepend(host);
          while (recentHosts.size() > 10) {
            recentHosts.removeLast();
          }
          Settings::setValue(Settings::Client::RecentRemoteHosts, recentHosts);
          QSignalBlocker hostnameBlocker(ui->cbHostname);
          ui->cbHostname->clear();
          ui->cbHostname->addItems(recentHosts);
          ui->cbHostname->setCurrentText(host);
        }
      }
    }
    if (isVisible()) {
      showFirstConnectedMessage();
    }
  }
}

void MainWindow::updateFingerprintButton()
{
  m_statusBar->setBtnFingerprintVisible(TlsUtility::isEnabled() && !m_fingerprint.data.isEmpty());
}

void MainWindow::hide()
{
#ifdef Q_OS_MACOS
  macOSNativeHide();
#else
  QMainWindow::hide();
#endif
  m_actionRestore->setVisible(true);
  m_actionMinimize->setVisible(false);
}

void MainWindow::changeEvent(QEvent *e)
{
  QMainWindow::changeEvent(e);
  if (e->type() == QEvent::PaletteChange) {
    updateIconTheme();
    if (const auto windowIcon = QIcon::fromTheme(kRevFqdnName); !windowIcon.isNull())
      setWindowIcon(windowIcon);
    setTrayIcon();
  } else if (e->type() == QEvent::LanguageChange) {
    ui->retranslateUi(this);
    updateModeControlLabels();
    updateNetworkInfo();
    updateStatus();
    serverClientsChanged({});
    updateText();
  }
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
  if (obj != ui->lineEditName || event->type() != QEvent::KeyPress)
    return false;
  if (const auto keyEvent = static_cast<QKeyEvent *>(event); keyEvent->key() != Qt::Key_Escape)
    return false;
  ui->lineEditName->hide();
  ui->lblComputerName->show();
  ui->btnEditName->show();
  ui->lineEditName->setText(Settings::value(Settings::Core::ComputerName).toString());
  toggleCanRunCore(canRunCore());
  return true;
}

void MainWindow::updateText()
{
  m_menuFile->setTitle(tr("文件(&F)"));
  m_menuEdit->setTitle(tr("编辑(&E)"));
  m_menuView->setTitle(tr("视图(&V)"));
  m_menuHelp->setTitle(tr("帮助(&H)"));

  m_actionMinimize->setText(tr("最小化到托盘(&M)"));
  m_actionQuit->setText(tr("退出(&Q)"));
  m_actionTrayQuit->setText(tr("退出(&Q)"));
  //: %1 will be the replaced with the appname
  m_actionRestore->setText(tr("打开 %1(&O)").arg(kAppName));
  m_actionSettings->setText(tr("偏好设置(&P)"));
  m_actionStartCore->setText(tr("启动(&S)"));
  m_actionRestartCore->setText(tr("重启(&R)"));
  m_actionStopCore->setText(tr("停止(&T)"));
  //: %1 will be the replaced with the appname
  m_actionAbout->setText(tr("关于 %1…").arg(kAppName));

  m_actionShowHelp->setText(tr("查看帮助(&H)"));

  //: start / restart core shortcut
  m_actionStartCore->setShortcut(QKeySequence(tr("Ctrl+S")));
  m_actionRestartCore->setShortcut(QKeySequence(tr("Ctrl+S")));

  //: stop core shortcut
  m_actionStopCore->setShortcut(QKeySequence(tr("Ctrl+T")));

  if (deskflow::platform::isWindows()) {
    //: Quit shortcut
    m_actionQuit->setShortcut(QKeySequence(tr("Ctrl+Q")));
    m_actionTrayQuit->setShortcut(QKeySequence(tr("Ctrl+Q")));
  }
}

void MainWindow::showConfigureServer(const QString &message)
{
  ServerConfigDialog dialog(this, serverConfig());
  dialog.message(message);
  if ((dialog.exec() == QDialog::Accepted) && m_coreProcess.isStarted()) {
    m_coreProcess.restart();
  }
}

void MainWindow::showConfigureClient()
{
  ClientConfigDialog dialog(this);
  if (dialog.exec() == QDialog::Accepted) {
    applyConfig();
    if (m_coreProcess.isStarted()) {
      m_coreProcess.restart();
    }
  }
}

void MainWindow::secureSocket(bool secureSocket)
{
  m_secureSocket = secureSocket;
  updateSecurityIcon(m_statusBar->securityIconVisible());
}

void MainWindow::updateComputerName()
{
  const auto computerName = Settings::value(Settings::Core::ComputerName).toString();
  ui->lblComputerName->setText(computerName);
  ui->lineEditName->setText(computerName);
  m_serverConfig.updateServerName();
}

void MainWindow::showAndActivate()
{
  const auto wasVisible = isVisible();
#ifdef Q_OS_MACOS
  forceAppActive();
#endif
  showNormal();
  raise();
  activateWindow();
  m_actionRestore->setVisible(false);
  m_actionMinimize->setVisible(true);
  if (!wasVisible)
    restoreWindow();
}

void MainWindow::showHostNameEditor()
{
  ui->lineEditName->show();
  ui->lblComputerName->hide();
  ui->btnEditName->hide();
  toggleCanRunCore(false);
  ui->lineEditName->setFocus();
}

void MainWindow::setHostName()
{
  ui->lineEditName->hide();
  ui->lblComputerName->show();
  ui->btnEditName->show();
  toggleCanRunCore(canRunCore());

  QString text = ui->lineEditName->text();
  const auto computerName = Settings::value(Settings::Core::ComputerName).toString();

  if (text == computerName)
    return;

  const bool isServer = ui->rbModeServer->isChecked();
  bool existingComputer = false;
  if (isServer)
    existingComputer = serverConfig().computerExists(text);

  if (!ui->lineEditName->hasAcceptableInput() || text.isEmpty() || existingComputer) {
    blockSignals(true);
    ui->lineEditName->setText(computerName);
    blockSignals(false);

    const auto title = tr("机器名不合法");
    QString body;
    if (existingComputer) {
      body = tr("该机器名已存在");
    } else {
      body =
          tr("这个机器名不合法。\n\n"
             "合法规则：\n"
             "• 只能使用字母和数字\n"
             "• 可以使用 _ 或 -\n"
             "• 长度 1 到 255 个字符");
    }
    QMessageBox::information(this, title, body);
    return;
  }

  ui->lblComputerName->setText(ui->lineEditName->text());
  Settings::setValue(Settings::Core::ComputerName, ui->lineEditName->text());
  if (isServer)
    serverConfig().updateServerName();
  applyConfig();
}

QString MainWindow::trustedFingerprintDatabase() const
{
  const bool isClient = m_coreProcess.mode() == CoreMode::Client;
  return isClient ? Settings::tlsTrustedServersDb() : Settings::tlsTrustedClientsDb();
}

bool MainWindow::generateCertificate()
{
  const auto certificate = Settings::value(Settings::Security::Certificate).toString();
  if (!QFile::exists(certificate) && !TlsUtility::generateCertificate()) {
    return false;
  }

  m_fingerprint = {QCryptographicHash::Sha256, TlsUtility::certFingerprint()};
  updateFingerprintButton();
  return true;
}

void MainWindow::serverClientsChanged(const QStringList &clients)
{
  if (m_coreProcess.mode() != CoreMode::Server || !m_coreProcess.isStarted())
    return;
  m_statusBar->setServerClients(clients);
}

void MainWindow::daemonIpcClientConnectionFailed()
{
  // V3.55 便携版根治：便携版核心以「桌面模式」运行，不依赖 Windows 后台服务(daemon)；
  // ZIP 便携包也没安装该服务，探测失败是预期行为，绝不能弹上游继承的「后台服务离线」框。
  //
  // 注意：不能用 Settings::isPortableMode()——它检查 settings/<kAppName>.conf，
  // 而 kAppName 已改名「七谷智能」，导致判断恒为 false，拦截失效。
  // 这里直接检查程序根目录的便携标记 portable.dat 是否存在，稳定可靠。
  const QString portableMarker =
      QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("portable.dat"));
  if (QFile::exists(portableMarker)) {
    qInfo("portable build: daemon connection failure ignored (desktop mode does not need it)");
    return;
  }

  if (deskflow::gui::messages::showDaemonOffline(this)) {
    m_coreProcess.retryDaemon();
  }
}

void MainWindow::toggleCanRunCore(bool enableButtons)
{
  const bool isStarted = m_coreProcess.isStarted();
  ui->btnToggleCore->setEnabled(enableButtons);
  ui->btnRestartCore->setEnabled(enableButtons && isStarted);
  m_actionStartCore->setEnabled(enableButtons);
  m_actionStopCore->setEnabled(enableButtons && isStarted);
}

void MainWindow::remoteHostChanged(const QString &newRemoteHost)
{
  m_coreProcess.setAddress(newRemoteHost);
  toggleCanRunCore(!newRemoteHost.isEmpty() && ui->rbModeClient->isChecked());
  if (newRemoteHost.isEmpty()) {
    Settings::setValue(Settings::Client::RemoteHost);
  } else {
    Settings::setValue(Settings::Client::RemoteHost, newRemoteHost);
  }
}

void MainWindow::updateIpLabel(const QStringList &addresses)
{
  const auto mode = m_coreProcess.mode();
  if (mode == CoreMode::None) {
    return;
  }

  static const auto colorText = QStringLiteral(R"(<span style="color:%1;">%2</span>)");
  const bool serverStarted = m_coreProcess.isStarted();
  const bool fixedIP = !Settings::value(Settings::Core::Interface).toString().isEmpty();

  if (!fixedIP && addresses.isEmpty() && !serverStarted || (serverStarted && m_serverStartSuggestedIP.isEmpty())) {
    ui->lblIpAddresses->setText(colorText.arg(palette().linkVisited().color().name(), tr("未检测到 IP")));
    ui->lblIpAddresses->setToolTip(tr("未能获取本机 IP，请检查网络连接是否正常。"));
    return;
  }

  // 设计稿里 IP 是裸值，不带「建议 IP：」这类前缀
  QString labelText;
  QString toolTipText = tr("<p>若通过机器名连接失败，可改用 %1</p>");

  const bool filterIpList = (serverStarted || fixedIP);
  const QRegularExpression ipListFilter(filterIpList ? QStringLiteral("(%1)").arg(m_serverStartIPs.join("|")) : "");
  const QStringList ipList = addresses.filter(ipListFilter);

  bool IPValid = true;
  if (filterIpList && (m_serverStartSuggestedIP != m_currentIpAddress) || !ipList.contains(m_serverStartSuggestedIP)) {
    IPValid = !ipList.isEmpty();
  }

  if (IPValid) {
    m_currentIpAddress = ipList.first();
    labelText.append(m_currentIpAddress);
  } else {
    labelText.append(colorText.arg(palette().linkVisited().color().name(), m_serverStartSuggestedIP));
    toolTipText.append(tr("\n绑定的 IP 已失效，可能需要重启服务端。"));
  }

  if (ipList.count() < 2 || fixedIP) {
    toolTipText = toolTipText.arg(tr("建议的 IP。"));
  } else {
    toolTipText = toolTipText.arg(tr("以下任一 IP：<br/>%1").arg(ipList.join("<br/>")));
  }

  ui->lblIpAddresses->setText(labelText);
  ui->lblIpAddresses->setToolTip(mode == CoreMode::Server ? toolTipText : QString());
}

void MainWindow::updateTimeoutDelay(int newDelay)
{
  m_statusBar->setConnectionInterval(newDelay);
}

void MainWindow::setHelpFilePath()
{
  const QString appPath = QCoreApplication::applicationDirPath();
  auto buildPath = QString("%1/../docs/HelpMain.md").arg(appPath);
  auto installPath = QString("%1/../share/doc/%2/HelpMain.md").arg(appPath, kAppId);
  if (deskflow::platform::isMac()) {
    installPath = QString("%1/../Resources/docs/HelpMain.md").arg(appPath);
    buildPath = QString("%1/../../../../docs/HelpMain.md").arg(appPath);
  } else if (deskflow::platform::isWindows()) {
    installPath = QString("%1/docs/HelpMain.md").arg(appPath);
  }

  buildPath = QDir::cleanPath(buildPath);
  installPath = QDir::cleanPath(installPath);

  if (QFile::exists(installPath))
    m_helpPath = QUrl::fromLocalFile(installPath);
  else if (QFile::exists(buildPath))
    m_helpPath = QUrl::fromLocalFile(buildPath);
  else
    m_helpPath = kUrlWiki;
}

void MainWindow::showHelpViewer() const
{
  if (m_helpPath.isLocalFile()) {
    HelpDialog dialogHelp(this->centralWidget(), m_helpPath);
    dialogHelp.exec();
  } else {
    QDesktopServices::openUrl(m_helpPath);
  }
}

bool MainWindow::canRunCore() const
{
  const auto mode = m_coreProcess.mode();
  const bool isServer = mode == Settings::CoreMode::Server;
  const bool isClient = mode == Settings::CoreMode::Client;
  return ((isServer || isClient) && (isClient && !ui->cbHostname->currentText().isEmpty()) || isServer);
}


