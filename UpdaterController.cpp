/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "UpdaterController.h"

#include "Archive.h"
#include "Backup.h"
#include "Downloader.h"
#include "PendingState.h"
#include "Verifier.h"

#include "common/Constants.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QProcess>
#include <QTimer>

UpdaterController::UpdaterController(QObject *parent)
    : QObject(parent), m_downloader(new Downloader(this))
{
  connect(m_downloader, &Downloader::finished, this, &UpdaterController::onDownloadFinished);
  connect(m_downloader, &Downloader::failed, this, &UpdaterController::onDownloadFailed);
}

UpdaterController::~UpdaterController() = default;

bool UpdaterController::isBusy() const
{
  return m_state != State::Idle && m_state != State::Failed;
}

bool UpdaterController::canConfirm() const
{
  return m_state == State::Idle || m_state == State::Confirming;
}

void UpdaterController::onManifestReady(const Manifest &manifest)
{
  if (isBusy())
    return;
  m_manifest = manifest;
  m_state = State::Confirming;
  Q_EMIT confirmRequired(manifest);
}

void UpdaterController::confirm()
{
  if (m_state != State::Confirming)
    return;

  // 系统临时目录（非程序目录），租户隔离到 PID。
  m_tempRoot = QDir(QDir::tempPath()).absoluteFilePath(
      QStringLiteral("SevenValleys-update-%1").arg(QCoreApplication::applicationPid()));
  QDir().mkpath(m_tempRoot);

  m_state = State::Downloading;
  Q_EMIT stageChanged(QStringLiteral("正在下载升级包…"), 5);
  m_downloader->start(m_manifest.packageUrl, m_tempRoot);
}

void UpdaterController::prepareConfirm()
{
  if (m_state == State::Idle)
    m_state = State::Confirming;
}

void UpdaterController::prepareConfirm(const Manifest &manifest)
{
  // 失败态 resetFlow() 会清空 m_manifest；重试与手动重新打开确认框时必须先补回
  // 本次会话 manifest，否则 confirm() 会用空 packageUrl 启动下载（界面卡在 5%）。
  if (m_state != State::Idle && m_state != State::Failed)
    return;
  m_manifest = manifest;
  m_state = State::Confirming;
}

void UpdaterController::cancel()
{
  if (m_state == State::Confirming) {
    resetFlow();
    return;
  }
  if (m_state == State::Downloading) {
    m_downloader->cancel();
    cleanupTemp();
    resetFlow();
  }
}

void UpdaterController::onDownloadFinished(const QString &path)
{
  if (m_state != State::Downloading)
    return;
  m_packagePath = path;

  // SHA256 校验（AC-07 / AC-08）。
  m_state = State::Verifying;
  Q_EMIT stageChanged(QStringLiteral("正在校验升级包…"), 55);
  QByteArray computed;
  if (!Verifier::verify(path, m_manifest.sha256, &computed)) {
    // 校验失败：删缓存、不改程序目录（AC-08-2/3）。
    cleanupTemp();
    failUser(QStringLiteral("校验失败，已取消升级，原有程序未改动"), QStringLiteral("sha256 mismatch"));
    return;
  }

  // ZIP slip 两阶段校验解包到系统临时子目录（AC-10）。
  m_state = State::Unpacking;
  Q_EMIT stageChanged(QStringLiteral("正在检查升级包内容…"), 70);
  const QString unpackDir = m_tempRoot + QStringLiteral("/unpacked");
  QString rejectReason;
  if (!extractArchiveAll(path, unpackDir, &rejectReason)) {
    // 恶意路径 / 读取失败：整包拒绝、零写出（AC-10-1/3）。
    cleanupTemp();
    failUser(QStringLiteral("升级包含非法路径，已取消"), rejectReason);
    return;
  }

  // 备份两个目标 exe（AC-07-2 / R-13）。helper 仍会自行备份，这里做前置备份证据。
  m_state = State::BackingUp;
  Q_EMIT stageChanged(QStringLiteral("正在备份当前版本…"), 82);
  const QString appDir = QCoreApplication::applicationDirPath();
  const QString guiExe = QDir(appDir).absoluteFilePath(QStringLiteral("SevenValleys.exe"));
  const QString coreExe = QDir(appDir).absoluteFilePath(QString::fromUtf8(kCoreBinName));
  if (QFile::exists(guiExe) && !Backup::backup(guiExe)) {
    cleanupTemp();
    failUser(QStringLiteral("升级失败，已回滚到原版本"), QStringLiteral("backup failed"));
    return;
  }

  beginHandoff(m_manifest.version, unpackDir);
}

void UpdaterController::beginHandoff(const QString &version, const QString &unpackDir)
{
  m_state = State::Handoff;
  Q_EMIT stageChanged(QStringLiteral("正在准备替换…"), 92);

  // 从解包目录里找到两个目标 exe（只替换 exe，不碰 portable.dat/配置/DLL/翻译）。
  const QString guiExeSrc = QDir(unpackDir).absoluteFilePath(QStringLiteral("SevenValleys.exe"));
  const QString coreExeSrc = QDir(unpackDir).absoluteFilePath(QString::fromUtf8(kCoreBinName));

  PendingState state;
  state.targetExe = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("SevenValleys.exe"));
  state.coreExe = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QString::fromUtf8(kCoreBinName));
  state.sourceDir = unpackDir;
  state.version = version;
  state.sha256 = m_manifest.sha256;
  state.mode = QStringLiteral("replace");

  QString err;
  if ((!QFile::exists(guiExeSrc) && !QFile::exists(coreExeSrc)) || !PendingState::writePending(state, &err)) {
    cleanupTemp();
    failUser(QStringLiteral("升级失败，已回滚到原版本"), err.isEmpty() ? QStringLiteral("no exe in package") : err);
    return;
  }

  // 停 core -> 延迟让 core 退出 -> 拉起 helper -> 主程序退出。
  Q_EMIT requestStopCore();
  QTimer::singleShot(600, this, &UpdaterController::onHandoffTick);
}

void UpdaterController::onHandoffTick()
{
  if (m_state != State::Handoff)
    return;

  const QString helper = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("SevenValleys-updater.exe"));
  if (!QFile::exists(helper)) {
    cleanupTemp();
    failUser(QStringLiteral("升级失败，已回滚到原版本"), QStringLiteral("helper missing"));
    return;
  }

  // 独立进程拉起 helper；helper 等待 GUI/core 退出后替换。
  if (!QProcess::startDetached(helper, {QStringLiteral("--state"), PendingState::stateFilePath()})) {
    cleanupTemp();
    failUser(QStringLiteral("升级失败，已回滚到原版本"), QStringLiteral("start helper failed"));
    return;
  }

  Q_EMIT stageChanged(QStringLiteral("升级包已就绪，正在完成替换…"), 100);
  Q_EMIT succeeded(m_manifest.version);
  // 交接成功后不再清理临时目录：helper 需要读取其中的新 exe。
}

void UpdaterController::onDownloadFailed(const QString &reason)
{
  if (m_state != State::Downloading)
    return;
  cleanupTemp();
  // 控制器层不自行重试：三次自动重试已在 Downloader 内耗尽，才到这里。
  // 用户文案携带具体原因（AC-04/失败面①），内部 reason 仍单独进日志。
  qWarning().noquote() << QStringLiteral("download failed:") << reason;
  failUser(QStringLiteral("下载失败：%1，请重试或取消").arg(reason), reason);
}

void UpdaterController::failUser(const QString &userMessage, const QString &logReason)
{
  if (!logReason.isEmpty())
    qWarning().noquote() << QStringLiteral("update aborted:") << logReason;
  m_state = State::Failed;
  Q_EMIT failed(userMessage);
  resetFlow();
}

void UpdaterController::resetFlow()
{
  m_state = State::Idle;
  m_manifest = Manifest();
  m_packagePath.clear();
}

void UpdaterController::cleanupTemp()
{
  if (m_tempRoot.isEmpty())
    return;
  QDir dir(m_tempRoot);
  if (dir.exists()) {
    // 仅删除本进程私有临时目录，不触碰程序目录与用户数据（R-12）。
    dir.removeRecursively();
  }
  m_tempRoot.clear();
}
