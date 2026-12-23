/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QStringList>

class QFile;
class QTcpServer;
class QTcpSocket;
class QWidget;

namespace deskflow::gui {

/**
 * @brief 局域网文件直传通道，与 core 的键鼠主循环完全隔离。
 *
 * 协议（单文件一次连接）：
 *   "SVFT" | uint32 headerLength (big endian) | JSON header | payload
 * JSON header: {name,size,sha256,rel,roots[],clip,batch}
 *  - rel    ：相对接收根目录的路径（"文件夹/子目录/文件.txt"），支持整目录复制
 *  - roots  ：本次复制/发送的顶层项目名，用于在接收端做重名去重
 *  - clip   ：true 表示这是「复制粘贴」发起，接收端收完后写回剪贴板
 *  - batch  ：同一批文件的标识
 *
 * 接收端落地到「下载/七谷智能接收」，重名自动加序号；收完校验 SHA256。
 * 100 MB 以内的文件由发送端直接推送；超过则由接收端先询问。
 */
class FileTransfer : public QObject
{
  Q_OBJECT

public:
  static constexpr qint64 kDirectSendLimit = 100LL * 1024 * 1024;
  static constexpr quint16 kDefaultPort = 24801;

  explicit FileTransfer(QObject *parent = nullptr);
  ~FileTransfer() override;

  bool start(quint16 port = kDefaultPort);
  [[nodiscard]] bool isListening() const;
  [[nodiscard]] quint16 port() const;

  /**
   * @brief 发送文件或整个目录
   * @param forClipboard true 表示由「复制文件」触发，接收端收完会把文件写回剪贴板，可直接 Ctrl+V 粘贴
   */
  void sendFiles(
      const QStringList &paths,
      const QString &host,
      quint16 port = kDefaultPort,
      bool forClipboard = false,
      bool forDesktopDrop = false
  );

  /** 接收确认弹窗的父窗口 */
  void setDialogParent(QWidget *parent);

  /** 默认接收目录（可在「接收时选择文件夹」里改，改过就记住） */
  static QString receiveDir();
  static QString currentBaseDir();
  /** 拖拽跨屏落地用的目录：对端桌面 */
  static QString dropDir();

Q_SIGNALS:
  void sendProgress(const QString &name, qint64 sent, qint64 total);
  void sendFinished(bool ok, const QString &message);
  void receiveFinished(const QString &savedPath);
  /** 剪贴板传输批次中已就绪的顶层项目（绝对路径），可增量更新 */
  void clipFilesReady(const QStringList &paths);
  void notification(const QString &title, const QString &body);

private:
  struct SendState
  {
    QFile *file = nullptr;
    QString name;
    qint64 size = 0;
    qint64 sent = 0;
    QByteArray hash;
    QByteArray preamble;
    qint64 preambleSent = 0;
    bool finished = false;
  };

  struct RecvState
  {
    enum class Phase
    {
      Magic,
      HeaderLength,
      Header,
      Payload
    };
    Phase phase = Phase::Magic;
    QByteArray buffer;
    quint32 headerLength = 0;
    QString name;
    QString expectedHash;
    qint64 size = -1;
    qint64 received = 0;
    QFile *file = nullptr;
    QString rel;
    QStringList roots;
    QString batch;
    bool clip = false;
    /** 这批是「拖到屏幕边缘跨屏投放」，落地到对端桌面 */
    bool drop = false;
    int rootIndex = -1;
    /** 对端已断开（数据可能已全部到达），此状态由 resumeBatch 收尾，不能提前 delete */
    bool peerClosed = false;
  };

  /** 同一批（一次复制/发送）内顶层目录的重名映射 */
  struct BatchInfo
  {
    QStringList origRoots;
    QStringList actualRoots;
    QStringList topPaths;
    /** 0=待询问 1=已同意 2=已拒绝 */
    int decision = 0;
    /** 正在弹窗询问，其它同批连接先挂起 */
    bool asking = false;
    /** 这批文件保存到的根目录 */
    QString baseDir;
    /** 询问弹窗要显示的信息（在头部预览时记下，弹窗移到定时器里再弹） */
    QString sender;
    QString label;
    qint64 size = 0;
  };

  void onNewConnection();
  void onReadyRead(QTcpSocket *socket);
  void resumeBatch(const QString &batchKey);
  /** 依次处理待询问的批次（一次只弹一个窗，避免嵌套模态） */
  void processAskQueue();
  /** 释放接收状态并删除未完成的临时文件 */
  void cleanupReceiver(QTcpSocket *socket);
  bool askReceivePermission(const QString &batchKey, const QString &sender, const QString &label, qint64 size);
  void pumpSend(QTcpSocket *socket);
  void finishSend(QTcpSocket *socket, bool ok, const QString &message);
  void ensureRecvDir();
  /** 等对端“松手”那一瞬，把文件挪到光标下的文件夹并摆在松手处 */
  void scheduleDropPlacement(const QString &stagedPath);
  void flushDropPlacement();
  /** 拖放批次的暂存目录（落点要到松手才知道，先收在这里） */
  static QString stagingDir(const QString &batchKey);

  QWidget *m_dialogParent = nullptr;

  QTcpServer *m_server = nullptr;
  QHash<QTcpSocket *, SendState *> m_senders;
  QHash<QTcpSocket *, RecvState *> m_receivers;
  QHash<QString, BatchInfo> m_batches;
  int m_pendingSends = 0;
  int m_failedSends = 0;
  QString m_lastError;
  QStringList m_pendingNames;
  /** 待询问的批次队列 + 同一时刻只允许一个询问弹窗 */
  QStringList m_askQueue;
  bool m_dialogActive = false;
  /** 待摆放落点的文件（等鼠标松开后一次性挪到松手处） */
  QStringList m_dropStaged;
  QTimer *m_dropTimer = nullptr;
  /** 拖拽刚跨过来那一刻的光标位置：松手时读到的点若被夹到屏幕边缘或跑飞，就用它兜底 */
  QPoint m_dropAnchor;
  bool m_dropAnchorValid = false;
};

} // namespace deskflow::gui
