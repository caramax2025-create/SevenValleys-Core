/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Messages.h"

#include "Logger.h"

#include "common/Settings.h"
#include "common/UrlConstants.h"
#include "common/VersionInfo.h"

#include <QCheckBox>
#include <QDialog>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <memory>

namespace deskflow::gui::messages {

namespace {
// 与登录框、升级确认框一致的暗色星空配色。
const auto kBgDeep = QStringLiteral("#0B1220");
const auto kFgBright = QStringLiteral("#E7F3FA");
const auto kFgSoft = QStringLiteral("#8FA6C4");
const auto kAccent = QStringLiteral("#4FC3F7");

// 深空风格的信息提示框，替代系统默认 QMessageBox（白底蓝 i 图标、尺寸过大、风格不一致）。
// 专用于首次连接成功提示：单一「确定」按钮，内容简洁，尺寸克制。
void showStyledInfo(QWidget *parent, const QString &title, const QString &message)
{
  QDialog dialog(parent);
  dialog.setWindowTitle(title);
  dialog.setModal(true);
  dialog.setStyleSheet(QStringLiteral("QDialog { background: %1; color: %2; }").arg(kBgDeep, kFgBright));
  dialog.setMinimumWidth(360);
  dialog.setMaximumWidth(460);

  auto *layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(20, 18, 20, 16);
  layout->setSpacing(10);

  auto *label = new QLabel(message, &dialog);
  label->setWordWrap(true);
  label->setTextFormat(Qt::RichText);
  label->setOpenExternalLinks(true);
  label->setStyleSheet(QStringLiteral("color: %1; font-size: 13px; line-height: 150%;").arg(kFgBright));
  layout->addWidget(label);

  auto *buttons = new QHBoxLayout();
  buttons->addStretch(1);
  auto *ok = new QPushButton(QStringLiteral("确定"), &dialog);
  ok->setStyleSheet(QStringLiteral(
      "QPushButton { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #3AA6D8,stop:1 #4FC3F7); "
      "color: #071522; border: none; border-radius: 6px; padding: 6px 24px; font-weight: bold; }"
      "QPushButton:hover { background: #6FD4FA; }"));
  ok->setDefault(true);
  buttons->addWidget(ok);
  layout->addSpacing(6);
  layout->addLayout(buttons);

  QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
  dialog.exec();
}
} // namespace

struct Errors
{
  static std::unique_ptr<QMessageBox> s_criticalMessage;
  static QStringList s_ignoredErrors;
};

std::unique_ptr<QMessageBox> Errors::s_criticalMessage;
QStringList Errors::s_ignoredErrors;

void raiseCriticalDialog()
{
  if (Errors::s_criticalMessage) {
    Errors::s_criticalMessage->raise();
  }
}

void showErrorDialog(const QString &message, const QString &fileLine, QtMsgType type)
{
  auto errorType = QtFatalMsg ? QObject::tr("fatal error") : QObject::tr("error");
  auto title = QStringLiteral("%1 %2").arg(kAppName, errorType);
  auto text = QObject::tr(
                  R"(<p>Please <a href="%1">report a bug</a>)"
                  " and copy/paste the following error:</p><pre>v%2\n%3\n%4</pre>"
  )
                  .arg(kUrlHelp, kVersion, message, fileLine);

  if (type == QtFatalMsg) {
    text.prepend(QObject::tr("<p>Sorry, a fatal error has occurred and the application must now exit.</p>\n"));
    // create a blocking message box for fatal errors, as we want to wait
    // until the dialog is dismissed before aborting the app.
    QMessageBox::critical(nullptr, title, text, QMessageBox::Abort);
    return;
  }

  text.prepend(QObject::tr("<p>Sorry, a critical error has occurred.</p>\n"));
  if (!Errors::s_ignoredErrors.contains(message)) {
    // prevent message boxes piling up by deleting the last one if it exists.
    // if none exists yet, then nothing will happen.
    Errors::s_criticalMessage.reset();

    // as we don't abort for critical messages, create a new non-blocking
    // message box. this is so that we don't block the message handler; if we
    // did, we would prevent new messages from being logged properly.
    // the memory will stay allocated until the app exits, which is acceptable.
    Errors::s_criticalMessage =
        std::make_unique<QMessageBox>(QMessageBox::Critical, title, text, QMessageBox::Ok | QMessageBox::Ignore);

    QObject::connect(
        Errors::s_criticalMessage.get(), &QMessageBox::finished, //
        [message](int result) {
          if (result == QMessageBox::Ignore) {
            Errors::s_ignoredErrors.append(message);
          }
        }
    );
    Errors::s_criticalMessage->open();
  }
}

QString fileLine(const QMessageLogContext &context)
{
  if (!context.file) {
    return {};
  }
  return QStringLiteral("%1:%2").arg(context.file, QString::number(context.line));
}

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
  const auto fileLine = messages::fileLine(context);
  Logger::instance()->handleMessage(type, fileLine, message);

  if (type == QtFatalMsg || type == QtCriticalMsg) {
    showErrorDialog(message, fileLine, type);
  }

  if (type == QtFatalMsg) {
    // developers: if you hit this line in your debugger, traverse the stack
    // to find the cause of the fatal error. important: crash the app on fatal
    // error to prevent the app being used in a broken state.
    //
    // hint: if you don't want to crash, but still want to show an error
    // message, use `qCritical()` instead of `qFatal()`. you should use
    // fatal errors when the app is in an unrecoverable state; i.e. it cannot
    // function correctly in it's current state and must be restarted.
    abort();
  }
}

void showCloseReminder(QWidget *parent)
{
  auto message = QObject::tr(
                     "<p>%1 will continue to run in the background and can be accessed via the %1 icon in your "
                     "system notifications area. This setting can be disabled.</p>"
  )
                     .arg(kAppName);

#if defined(Q_OS_LINUX)
  message.append(
      QObject::tr(
          "<p>On Linux systems using GNOME 3, the notification area might be disabled. "
          R"(You may need to <a href="%1">enable an extension</a> to see the %2 tray icon.</p>)"
      )
          .arg(kUrlGnomeTrayFix, kAppName)
  );
#endif

  QMessageBox::information(parent, kAppName, message);
}

void showFirstServerStartMessage(QWidget *parent)
{
  QMessageBox::information(
      parent, QObject::tr("%1 Server").arg(kAppName),
      QObject::tr(
          "<p>Great, the %1 server is now running.</p>"
          "<p>Now you can connect your client computers to this server. "
          "You should see a prompt here on the server when a new client tries to connect.</p>"
      )
          .arg(kAppName)
  );
}

void showFirstConnectedMessage(QWidget *parent)
{
  // 简洁中文提示，深空风格弹窗（替代系统白底大窗）。
  const auto title = QStringLiteral("%1 已连接").arg(kAppName);

  QString detail;
  if (Settings::value(Settings::Core::CoreMode).value<Settings::CoreMode>() == Settings::Server) {
    detail = QStringLiteral("现在可以把鼠标移到另一台电脑，跨屏操作、复制粘贴文字和文件了。");
  } else {
    detail = QStringLiteral("现在可以从另一台电脑远程控制这台机器，跨屏复制粘贴文字和文件了。");
  }

  using ProcessMode = Settings::ProcessMode;
  QString hint;
  if (Settings::value(Settings::Core::ProcessMode).value<ProcessMode>() == ProcessMode::Desktop &&
      !Settings::value(Settings::Gui::CloseToTray).toBool()) {
    hint = QStringLiteral("请保持本窗口打开或最小化，程序才能继续在后台运行。");
  } else {
    hint = QStringLiteral("可以关闭本窗口，程序会在后台继续运行。");
  }

  const auto message = QStringLiteral(
                           "<div style='color:%1'>"
                           "<div style='font-size:14px;font-weight:bold;color:%2;margin-bottom:10px;'>%3</div>"
                           "<div style='line-height:160%;'>%4<br>%5</div>"
                           "</div>")
                           .arg(kFgBright, kAccent, title, detail, hint);
  showStyledInfo(parent, title, message);
}

bool showNewClientPrompt(QWidget *parent, const QString &clientName)
{
  if (Settings::value(Settings::Security::TlsEnabled).toBool() &&
      Settings::value(Settings::Security::CheckPeers).toBool()) {
    // When peer auth is enabled you will be prompted to allow the connection before seeing this dialog.
    // This is why we do not show a dialog with an option to ignore the new client
    QMessageBox::information(
        parent, QObject::tr("%1 - New Client").arg(kAppName),
        QObject::tr(
            "A new client called '%1' has been accepted. You'll need to add it to your server's computer layout."
        )
            .arg(clientName)
    );
    return true;
  }
  QMessageBox message(parent);
  message.addButton(QObject::tr("Ignore"), QMessageBox::RejectRole);
  message.addButton(QObject::tr("Add client"), QMessageBox::AcceptRole);
  message.setText(QObject::tr("A new client called '%1' wants to connect").arg(clientName));
  message.exec();
  return message.buttonRole(message.clickedButton()) == QMessageBox::AcceptRole;
}

bool showUpdateCheckOption(QWidget *parent)
{
  QMessageBox message(parent);
  message.addButton(QObject::tr("No thanks"), QMessageBox::RejectRole);
  const auto checkButton = message.addButton(QObject::tr("Check for updates"), QMessageBox::AcceptRole);
  message.setText(
      QObject::tr(
          "<p>Would you like to check for updates when %1 starts?</p>"
          "<p>Checking for updates requires an Internet connection.</p>"
          "<p>URL: <pre>%2</pre></p>"
      )
          .arg(kAppName, Settings::value(Settings::Gui::UpdateCheckUrl).toString())
  );

  message.exec();
  return message.clickedButton() == checkButton;
}

bool showDaemonOffline(QWidget *parent)
{
  // V3.55：上游原生 QMessageBox 会以系统白底渲染，却继承主窗口「浅色字」样式表，
  // 导致白底浅字看不清；且翻译条目 unfinished 会回退成英文。这里显式套暗色星空样式并写死中文。
  const QString darkDialog = QStringLiteral(
      "QMessageBox{background:#0B1220;}"
      "QLabel{color:#E6F1FA;font-size:13px;}"
      "QPushButton{color:#EAF4FF;background:#16304C;border:1px solid #2B5C86;"
      "border-radius:6px;padding:6px 18px;min-width:72px;}"
      "QPushButton:hover{background:#1E4570;}"
  );
  QMessageBox message(parent);
  message.setStyleSheet(darkDialog);
  message.setIcon(QMessageBox::Warning);
  message.setWindowTitle(QStringLiteral("后台服务离线"));

  message.addButton(QStringLiteral("重试"), QMessageBox::AcceptRole);
  const auto ignore = message.addButton(QStringLiteral("忽略"), QMessageBox::RejectRole);
  const auto disable = message.addButton(QStringLiteral("禁用"), QMessageBox::NoRole);

  message.setText(
      QStringLiteral(
          "<p>无法找到 %1 的后台服务（daemon）。</p>"
          "<p>后台服务用于让 %1 在 UAC 弹窗和登录界面下继续工作。</p>"
          "<p>如果您有意停用了后台服务，可点击「禁用」不再使用它。</p>"
          "<p>如果不是您主动停止的，服务可能出现了问题，请点击「重试」，或在 Windows 服务中重启 %1 服务。</p>"
      )
          .arg(kAppName)
  );
  message.exec();

  if (message.clickedButton() == ignore) {
    return false;
  } else if (message.clickedButton() == disable) {
    Settings::setValue(Settings::Core::ProcessMode, Settings::ProcessMode::Desktop);
    return false;
  }

  return true;
}

} // namespace deskflow::gui::messages
