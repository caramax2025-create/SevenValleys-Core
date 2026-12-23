/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * UpdaterController：二期总控状态机（P2 §2.1 / §3.2）。
 * 编排：下载 -> SHA256 -> ZIP slip 校验解包 -> 备份 -> 写 pending.json -> 停 core -> 拉起 helper -> 主程序退出。
 * 唯一持有写盘与网络下载权限；不直接替换正在运行的 exe（交给独立 helper）。
 */

#pragma once

#include "Manifest.h"

#include <QObject>
#include <QString>

class Downloader;

class UpdaterController : public QObject
{
  Q_OBJECT
public:
  explicit UpdaterController(QObject *parent = nullptr);
  ~UpdaterController() override;

  /** 是否正在升级流程中（确认弹窗打开或已开始下载）。 */
  bool isBusy() const;
  /** 是否允许展示确认框（仅 Idle / Confirming 态；下载/校验/解包/交接中不允许）。 */
  bool canConfirm() const;

public Q_SLOTS:
  /** 收到已校验 manifest：记录并发 confirmRequired（不下载、不写盘）。 */
  void onManifestReady(const Manifest &manifest);
  /** 用户在确认框点了「确认」：开始下载。 */
  void confirm();
  /** 用户在确认框点了「取消」或关闭：回到空闲。 */
  void cancel();
  /** 仅把状态机置于 Confirming（不发射 confirmRequired），供 UI 按钮分支自行弹框后调用 confirm()。 */
  void prepareConfirm();
  /**
   * 带 manifest 的 prepareConfirm：重试/手动再次打开时，控制器 m_manifest 可能已被
   * resetFlow() 清空，必须先恢复本次会话的 manifest，否则 confirm() 会拿空 URL 下载。
   */
  void prepareConfirm(const Manifest &manifest);

Q_SIGNALS:
  /** 需要弹确认框，UI 层据此展示 UpdateConfirmDialog。 */
  void confirmRequired(const Manifest &manifest);
  /** 阶段进度文本（下载/校验/解包/备份/交接）。 */
  void stageChanged(const QString &stage, int percent);
  /** 流程成功进入 helper 交接（UI 可展示进度）。 */
  void succeeded(const QString &version);
  /** 失败：reason 为面向用户的固定中文串，不含路径/堆栈（R-19）。 */
  void failed(const QString &userMessage);
  /** 请求主程序停止 core（由 MainWindow 调 CoreProcess::stop()）。 */
  void requestStopCore();

private Q_SLOTS:
  void onDownloadFinished(const QString &path);
  void onDownloadFailed(const QString &reason);
  void onHandoffTick();

private:
  enum class State
  {
    Idle,
    Confirming,
    Downloading,
    Verifying,
    Unpacking,
    BackingUp,
    Handoff,
    Failed
  };

  void resetFlow();
  void failUser(const QString &userMessage, const QString &logReason);
  void cleanupTemp();
  void beginHandoff(const QString &version, const QString &unpackDir);

  Downloader *m_downloader = nullptr;
  Manifest m_manifest;
  QString m_tempRoot;    // 系统临时目录 SevenValleys-update-<pid>
  QString m_packagePath; // 下载完成的 ZIP
  State m_state = State::Idle;
};
