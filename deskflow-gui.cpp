/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Chris Rizzitello <sithord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2024 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2008 Volker Lanz <vl@fidra.de>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/Constants.h"
#include "common/ExitCodes.h"
#include "common/I18N.h"
#include "common/PlatformInfo.h"
#include "common/Settings.h"
#include "common/UrlConstants.h"
#include "common/VersionInfo.h"
#include "gui/Diagnostic.h"
#include "gui/dialogs/AuthDialog.h"
#include "gui/dialogs/CloudAuthClient.h"
#include "gui/MainWindow.h"
#include "gui/Messages.h"
#include "gui/StyleUtils.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDialog>
#include <QDateTime>
#include <QEventLoop>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QSharedMemory>
#if defined(Q_OS_WIN)
#include <QSettings>
#endif

#if defined(Q_OS_MACOS)
#include <Carbon/Carbon.h>
#include <cstdlib>
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
#include "platform/XDGPortalRegistry.h"
#endif

using namespace deskflow::gui;

#if defined(Q_OS_MACOS)
bool checkMacAssistiveDevices();
#endif

const static auto kHeader = QStringLiteral("%1: %2\n").arg(kAppName, kDisplayVersion);

int main(int argc, char *argv[])
{
  // Do not show ICC messages
#if defined(Q_OS_UNIX) && defined(QT_DEBUG)
  // Fixes Fedora bug where qDebug() messages aren't printed.
  QLoggingCategory::setFilterRules(QStringLiteral("*.debug=true\nqt.*=false"));
#else
  QLoggingCategory::setFilterRules(QStringLiteral("qt.gui.icc=false"));
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
  if (QT_VERSION < QT_VERSION_CHECK(6, 10, 0))
    deskflow::platform::setAppId();
#endif

  QCoreApplication::setApplicationName(kAppName);
  QCoreApplication::setOrganizationName(kAppName);
  QCoreApplication::setApplicationVersion(kVersion);
  QCoreApplication::setOrganizationDomain(kOrgDomain); // used in prefix, can't be a url
  QGuiApplication::setDesktopFileName(kRevFqdnName);

  QApplication app(argc, argv);

  // Every widget must start from a family that covers Han, and font merging is
  // switched off. With merging enabled, the first glyph the family lacks sends
  // Qt into QWindowsDirectWriteFontDatabase::populateFamily to enumerate every
  // installed family, and on machines with many third-party CJK fonts that
  // enumeration takes the process down (confirmed from a full memory dump:
  // rip landed on DWrite.dll+0 with populateFamily on the stack).
  QFont appFont(QStringLiteral("Microsoft YaHei UI"), 9);
  appFont.setStyleStrategy(QFont::NoFontMerging);
  app.setFont(appFont);

  // Ensure the I18N object is made before strings
  QTextStream(stdout) << "initial language: " << I18N::currentLanguage() << '\n';

  // Add Command Line Options
  auto helpOption = QCommandLineOption({"h", "help"}, "Display Help on the command line");
  auto versionOption = QCommandLineOption({"v", "version"}, "Display version information");
  auto resetOption = QCommandLineOption("reset", "Reset all settings");
  auto autoStartOption = QCommandLineOption("autostart", "Started by the Windows logon entry, stay in the tray");

  QCommandLineParser parser;
  parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
  parser.addOption(helpOption);
  parser.addOption(versionOption);
  parser.addOption(resetOption);
  parser.addOption(autoStartOption);
  parser.parse(QCoreApplication::arguments());

  const bool startedByLogon = parser.isSet(autoStartOption);

  if (!parser.errorText().isEmpty()) {
    qCritical().noquote() << parser.errorText() << "\nUse --help for more information.";
    return s_exitArgs;
  }

  if (parser.isSet(helpOption)) {
    QTextStream(stdout) << kHeader << QStringLiteral("  %1\n\n").arg(kAppDescription)
                        << parser.helpText().replace(QApplication::applicationFilePath(), kAppId);
    return s_exitSuccess;
  }

  if (parser.isSet(versionOption)) {
    QTextStream(stdout) << kHeader << kCopyright << Qt::endl;
    return s_exitSuccess;
  }

  const auto shmId = QStringLiteral("%1-gui").arg(kAppId);
  // Create a shared memory segment with a unique key
  // This is to prevent a new instance from running if one is already running
  QSharedMemory sharedMemory(shmId);

  // Attempt to attach first and detach in order to clean up stale shm chunks
  // This can happen if the previous instance was killed or crashed
  if (sharedMemory.attach())
    sharedMemory.detach();

  // If we can create 1 byte of SHM we are the only instance
  if (!sharedMemory.create(1)) {
    // Ping the running instance to have it show itself
    QLocalSocket socket;
    socket.connectToServer(shmId, QLocalSocket::ReadOnly);
    if (!socket.waitForConnected()) {
      // If we can't connect to the other instance tell the user its running.
      // This should never happen but just incase we should show something
      QMessageBox::information(nullptr, kAppName, QObject::tr("%1 is already running").arg(kAppName));
    }
    socket.disconnectFromServer();
    return s_exitDuplicate;
  }

  if (!deskflow::platform::isMac() && qEnvironmentVariable("XDG_CURRENT_DESKTOP") != QLatin1String("KDE")) {
    QApplication::setStyle("fusion");
  }

  // Sets the fallback icon path and fallback theme
  updateIconTheme();

  qInstallMessageHandler(deskflow::gui::messages::messageHandler);
  qInfo("%s v%s", kAppName, kDisplayVersion);

#if defined(Q_OS_MACOS)

  if (app.applicationDirPath().startsWith("/Volumes/")) {
    QString msgBody = QStringLiteral(
        "Please drag %1 to the Applications folder, "
        "and open it from there."
    );
    QMessageBox::information(nullptr, kAppName, msgBody.arg(kAppName));
    return 1;
  }

  if (!checkMacAssistiveDevices()) {
    return 1;
  }
#endif

  // --no-reset
  if (parser.isSet(resetOption)) {
    diagnostic::clearSettings(false);
  }

  // ---- 启动看门狗：市场端最怕的是「装完第一次打开就闪退，而且以后永远打不开」----
  // 做法：构造 MainWindow 之前先落一个标记文件，构造完成并显示成功后立刻删掉。
  // 下次启动若发现标记还在，说明上一次在 MainWindow 构造期异常退出（0xC0000005），
  // 此时把用户配置改名备份、让程序以默认配置重新起来，用户至少能进到界面。
  // 连续第二次仍崩，说明不是配置引起的（显卡/驱动等），就不再重置配置，只记录，避免反复清空设置。
  QDir().mkpath(Settings::UserDir);
  const auto guardFile = QDir(Settings::UserDir).absoluteFilePath(QStringLiteral("launch-in-progress"));
  const auto crashCountFile = QDir(Settings::UserDir).absoluteFilePath(QStringLiteral("launch-crash-count"));

  if (QFile::exists(guardFile)) {
    QFile::remove(guardFile);

    int crashCount = 0;
    {
      QFile counter(crashCountFile);
      if (counter.open(QIODevice::ReadOnly | QIODevice::Text))
        crashCount = counter.readAll().trimmed().toInt();
    }
    ++crashCount;

    if (crashCount <= 1) {
      const auto conf = Settings::UserSettingFile;
      if (QFile::exists(conf)) {
        const auto stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        const auto backup = QStringLiteral("%1.corrupt-%2").arg(conf, stamp);
        if (QFile::rename(conf, backup))
          qWarning().noquote() << "last launch crashed during startup; previous settings moved to" << backup;
      }
    } else {
      qWarning() << "startup crashed again after settings were reset; keeping current settings";
    }

    QFile counter(crashCountFile);
    if (counter.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
      counter.write(QByteArray::number(crashCount));
  }

  {
    QFile guard(guardFile);
    if (guard.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
      guard.write(QByteArray::number(QCoreApplication::applicationPid()));
      guard.close();
    }
  }

#if defined(Q_OS_WIN)
  // 首次运行默认开启「Windows 登录时自动启动」：面向客户交付，装完就该能用，
  // 不让用户在「服务器配置 → 高级 → 杂项」里自己找。只做一次，之后完全尊重用户的勾选状态。
  // 之后每次启动都会把注册表里的路径校正到当前 exe，避免换目录/换版本后自启指向不存在的文件。
  {
    const auto autoStartMarker = QDir(Settings::UserDir).absoluteFilePath(QStringLiteral("autostart-initialized"));
    QSettings runKey(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat
    );
    const auto exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const auto wanted = QStringLiteral("\"%1\" --autostart").arg(exe);

    if (!QFile::exists(autoStartMarker)) {
      if (!runKey.contains(QStringLiteral("SevenValleys"))) {
        runKey.setValue(QStringLiteral("SevenValleys"), wanted);
        runKey.sync();
      }
      QFile marker(autoStartMarker);
      if (marker.open(QIODevice::WriteOnly))
        marker.close();
    } else if (runKey.contains(QStringLiteral("SevenValleys"))) {
      const auto current = runKey.value(QStringLiteral("SevenValleys")).toString();
      if (current != wanted) {
        qInfo("refreshing logon entry: %s", qPrintable(wanted));
        runKey.setValue(QStringLiteral("SevenValleys"), wanted);
        runKey.sync();
      }
    }
  }
#endif

  // ---- V3.55 账号门禁：每次启动必须手动登录（不做静默续期，消除免密隐患）----
  // 若用户此前勾选了「保存密码」，登录框会自动填入账号密码，但仍需点「登录」确认。
  QString account;
  {
    AuthDialog authDialog;
    if (authDialog.exec() != QDialog::Accepted) {
      qInfo() << "auth dialog dismissed; exiting";
      return s_exitSuccess;
    }
    account = authDialog.account();
  }
  qInfo() << "user authenticated:" << qPrintable(account);

  MainWindow mainWindow;
  mainWindow.setAccount(account);
  mainWindow.open();

  // 开机自启时只驻留托盘，不把窗口弹到用户面前
  if (startedByLogon && mainWindow.isVisible())
    mainWindow.hide();

  // 构造期安全通过，撤掉标记并清零计数
  QFile::remove(guardFile);
  QFile::remove(crashCountFile);

  return QApplication::exec();
}

#if defined(Q_OS_MACOS)
bool checkMacAssistiveDevices()
{
  // new in mavericks, applications are trusted individually
  // with use of the accessibility api. this call will show a
  // prompt which can show the security/privacy/accessibility
  // tab, with a list of allowed applications. deskflow should
  // show up there automatically, but will be unchecked.

  if (AXIsProcessTrusted()) {
    return true;
  }

  const void *keys[] = {kAXTrustedCheckOptionPrompt};
  const void *trueValue[] = {kCFBooleanTrue};
  CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, trueValue, 1, nullptr, nullptr);

  bool result = AXIsProcessTrustedWithOptions(options);
  CFRelease(options);
  return result;
}
#endif
