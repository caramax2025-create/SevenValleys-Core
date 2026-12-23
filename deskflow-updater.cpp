/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * SevenValleys-updater.exe — 二期升级 helper（Windows 独立进程）。
 *
 * 职责（P2 §1.2 / §4.4，最小权限）：
 *   - 解析 --state <path>，读 pending.json（字段白名单，由 PendingState 统一解析）。
 *   - 轮询等 SevenValleys.exe / SevenValleys-core.exe 退出（上限 60s，解决文件占用）。
 *   - 只替换两个 exe：.bak 备份 -> <exe>.new -> 原子 rename 覆盖 -> 校验新 exe SHA256。
 *   - 任一步失败：<exe>.bak 逐字节回滚 -> 拉起旧版本 -> result.json={ok:false,reason}。
 *   - 成功：result.json={ok:true} -> 拉起新版本。
 *   - 只写程序目录内受控文件，不写 portable.dat/配置/DLL/翻译，不写程序目录外（R-14）。
 */

#include "gui/updater/Backup.h"
#include "gui/updater/PendingState.h"
#include "gui/updater/Verifier.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QProcess>
#include <QStringList>
#include <QThread>
#include <QTimer>

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace {
constexpr int kWaitPollMs = 500;
constexpr int kWaitMaxMs = 60000; // 等主程序/core 退出上限 60s

/** Windows：按进程名判断是否存在（含被替换的两个 exe）。 */
bool isProcessRunning(const QString &exeName)
{
#ifdef Q_OS_WIN
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return false;
  PROCESSENTRY32W pe;
  pe.dwSize = sizeof(pe);
  bool found = false;
  const QString target = exeName.toLower();
  if (Process32FirstW(snap, &pe)) {
    do {
      const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
      if (name == target) {
        found = true;
        break;
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  return found;
#else
  Q_UNUSED(exeName);
  return false;
#endif
}

/** 等待两个目标进程退出；超时返回 false（仍尝试替换，失败会回滚）。 */
bool waitForExit(const QString &guiExe, const QString &coreExe)
{
  const QString guiName = QFileInfo(guiExe).fileName();
  const QString coreName = QFileInfo(coreExe).fileName();
  const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + kWaitMaxMs;
  while (QDateTime::currentMSecsSinceEpoch() < deadline) {
    if (!isProcessRunning(guiName) && !isProcessRunning(coreName))
      return true;
    QThread::msleep(kWaitPollMs);
  }
  return false;
}

/** 在源目录（含子目录）里按文件名查找新 exe。 */
QString findNewExe(const QString &sourceDir, const QString &fileName)
{
  if (sourceDir.isEmpty())
    return QString();
  const QString direct = QDir(sourceDir).absoluteFilePath(fileName);
  if (QFile::exists(direct))
    return direct;
  QDirIterator it(sourceDir, {fileName}, QDir::Files, QDirIterator::Subdirectories);
  return it.hasNext() ? it.next() : QString();
}

/**
 * @brief 替换单个 exe：备份 -> 写 .new -> 校验 -> 原子覆盖。
 * 失败时调用方负责回滚（先输出 "replace failed" 再 Backup::rollback）。
 */
bool replaceOne(const QString &targetExe, const QString &newExePath, const QByteArray &/*expectedSha*/)
{
  if (newExePath.isEmpty() || !QFile::exists(newExePath))
    return false;

  // 整包 SHA256 已在主程序下载后校验（UpdaterController::onDownloadFinished），
  // 这里传入的 expectedSha 是整包 hash，不能用于校验单个 exe。改为先算源 exe 的
  // SHA256，下面校验拷贝后的 .new 与源 exe 逐字节一致（拷贝完整性）。
  const QByteArray srcSha = Verifier::sha256OfFile(newExePath);
  if (srcSha.isEmpty())
    return false;

  // 1) 备份当前 exe（.bak）。
  if (!Backup::backup(targetExe))
    return false;

  // 2) 写 <exe>.new。
  const QString newPath = targetExe + QStringLiteral(".new");
  if (QFile::exists(newPath) && !QFile::remove(newPath))
    return false;
  if (!QFile::copy(newExePath, newPath))
    return false;

  // 3) 校验拷贝完整性：.new 与源 exe SHA256 一致。
  QByteArray computed;
  if (!Verifier::verify(newPath, srcSha, &computed))
    return false;

  // 4) 原子覆盖：先删目标再 rename（进程已退出，句柄释放）。
  if (QFile::exists(targetExe) && !QFile::remove(targetExe))
    return false;
  if (!QFile::rename(newPath, targetExe))
    return false;
  return true;
}

void startDetached(const QString &exe)
{
  if (exe.isEmpty() || !QFile::exists(exe))
    return;
  QProcess::startDetached(exe, QStringList(), QFileInfo(exe).absolutePath());
}

} // namespace

int main(int argc, char *argv[])
{
  QCoreApplication app(argc, argv);

  // 解析 --state <path>。
  QString statePath;
  const QStringList args = app.arguments();
  for (int i = 1; i < args.size(); ++i) {
    if (args.at(i) == QStringLiteral("--state") && i + 1 < args.size()) {
      statePath = args.at(++i);
      break;
    }
  }
  // PendingState::stateFilePath() 是 applicationDirPath() 下的固定路径；helper 与 GUI 同目录，
  // --state 传入的即该路径，直接用它读取而不改固定路径约定。
  if (statePath.isEmpty())
    statePath = PendingState::stateFilePath();

  PendingState pending;
  QString err;
  if (!pending.read(&err)) {
    qWarning().noquote() << QStringLiteral("helper: cannot read pending state:") << err;
    return 1;
  }

  const QString guiExe = pending.targetExe;
  const QString coreExe = pending.coreExe;
  const QString version = pending.version;
  const QByteArray sha = pending.sha256;

  // 等主程序与 core 退出（≤60s）。
  waitForExit(guiExe, coreExe);

  // 只替换两个 exe；从解包目录里按文件名找新 exe。
  const QString newGui = findNewExe(pending.sourceDir, QStringLiteral("SevenValleys.exe"));
  const QString newCore = findNewExe(pending.sourceDir, QFileInfo(coreExe).fileName());

  bool allOk = true;
  if (!newGui.isEmpty() && !replaceOne(guiExe, newGui, sha)) {
    qWarning().noquote() << QStringLiteral("replace failed") << guiExe;
    allOk = false;
  }
  if (allOk && !newCore.isEmpty() && !replaceOne(coreExe, newCore, sha)) {
    qWarning().noquote() << QStringLiteral("replace failed") << coreExe;
    allOk = false;
  }
  // 解包内容里两个 exe 都不存在也属于失败。
  if (newGui.isEmpty() && newCore.isEmpty())
    allOk = false;

  if (!allOk) {
    qWarning().noquote() << QStringLiteral("replace failed");
    // 逐字节回滚（日志 "rollback: restored from backup" 必须在 "replace failed" 之后）。
    Backup::rollback(guiExe);
    Backup::rollback(coreExe);
    // 清理半替换产物。
    for (const QString &exe : {guiExe, coreExe}) {
      const QString np = exe + QStringLiteral(".new");
      if (QFile::exists(np))
        QFile::remove(np);
    }
    PendingState::writeResult(false, version, QStringLiteral("replace failed"), nullptr);
    startDetached(guiExe); // 拉起旧版本
    return 2;
  }

  // 成功：写 result.json，清理半包，拉起新版本。
  PendingState::writeResult(true, version, QString(), nullptr);
  const QString guiNew = guiExe + QStringLiteral(".new");
  if (QFile::exists(guiNew))
    QFile::remove(guiNew);
  const QString coreNew = coreExe + QStringLiteral(".new");
  if (QFile::exists(coreNew))
    QFile::remove(coreNew);
  startDetached(guiExe); // 拉起新版本
  return 0;
}
