/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "transfer/FileTransfer.h"

#include "transfer/DropDestination.h"

#include "common/Settings.h"

#include <QCryptographicHash>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <cstring>
#include <thread>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#endif

namespace deskflow::gui {

namespace {
constexpr char kMagic[4] = {'S', 'V', 'F', 'T'};
constexpr qint64 kSendBlock = 256 * 1024;

struct SendEntry
{
  QString abs;
  QString rel;
};

void collectDir(const QString &dirPath, const QString &relPrefix, QList<SendEntry> &out, int depth)
{
  if (depth > 16)
    return;
  const QDir dir(dirPath);
  const auto items = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  for (const auto &item : items) {
    const QString rel = relPrefix + QLatin1Char('/') + item.fileName();
    if (item.isDir())
      collectDir(item.absoluteFilePath(), rel, out, depth + 1);
    else if (item.isFile())
      out.append({item.absoluteFilePath(), rel});
  }
}

/** 在接收目录内找一个不冲突的名字（"报告.pdf" → "报告 (2).pdf"） */
QString uniqueBaseName(const QString &baseDir, const QString &desired)
{
  QString candidate = desired;
  int index = 1;
  while (QFileInfo::exists(QDir(baseDir).absoluteFilePath(candidate)))
    candidate = QStringLiteral("%1 (%2)").arg(desired).arg(++index);
  return candidate;
}
} // namespace

FileTransfer::FileTransfer(QObject *parent) : QObject(parent)
{
}

FileTransfer::~FileTransfer()
{
  for (auto it = m_senders.begin(); it != m_senders.end(); ++it) {
    if (it.value()->file)
      it.value()->file->close();
    delete it.value()->file;
    delete it.value();
  }
  for (auto it = m_receivers.begin(); it != m_receivers.end(); ++it) {
    if (it.value()->file)
      it.value()->file->close();
    delete it.value()->file;
    delete it.value();
  }
}

QString FileTransfer::receiveDir()
{
  auto base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  if (base.isEmpty())
    base = QDir::homePath();
  return QDir(base).absoluteFilePath(QStringLiteral("七谷智能接收"));
}

QString FileTransfer::currentBaseDir()
{
  const QString saved = Settings::value(QStringLiteral("gui/receiveDir")).toString().trimmed();
  if (!saved.isEmpty() && QFileInfo(saved).isDir())
    return saved;
  return receiveDir();
}

QString FileTransfer::dropDir()
{
  QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
  if (desktop.isEmpty())
    desktop = QDir(QDir::homePath()).absoluteFilePath(QStringLiteral("Desktop"));
  return desktop;
}

void FileTransfer::setDialogParent(QWidget *parent)
{
  m_dialogParent = parent;
}

QString FileTransfer::stagingDir(const QString &batchKey)
{
  auto base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  if (base.isEmpty())
    base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  const QString safe = batchKey.isEmpty() || batchKey == QStringLiteral("-")
                           ? QStringLiteral("single")
                           : QString(batchKey).replace(QRegularExpression(QStringLiteral("[^0-9A-Za-z_-]")), QStringLiteral("_"));
  return QDir(base).absoluteFilePath(QStringLiteral("staging/") + safe);
}

void FileTransfer::scheduleDropPlacement(const QString &stagedPath)
{
  if (stagedPath.isEmpty())
    return;

  m_dropStaged << stagedPath;

  // 拖拽刚跨到这台机器上时先记一个锚点，松手时读到的坐标若不可信就拿它兜底
  if (!m_dropAnchorValid) {
    m_dropAnchor = QCursor::pos();
    m_dropAnchorValid = true;
    qInfo("cross-drop: anchor %d,%d", m_dropAnchor.x(), m_dropAnchor.y());
  }

  bool leftDown = false;
#ifdef Q_OS_WIN
  leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
#endif
  if (!leftDown) {
    flushDropPlacement();
    return;
  }

  // 手指还没松开：等松开那一刻再挪，落点和落点文件夹才准
  if (m_dropTimer != nullptr)
    return;
  m_dropTimer = new QTimer(this);
  m_dropTimer->setInterval(8);
  connect(m_dropTimer, &QTimer::timeout, this, [this] {
#ifdef Q_OS_WIN
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
      return;
#endif
    flushDropPlacement();
  });
  m_dropTimer->start();
}

void FileTransfer::flushDropPlacement()
{
  if (m_dropTimer != nullptr) {
    m_dropTimer->stop();
    m_dropTimer->deleteLater();
    m_dropTimer = nullptr;
  }
  if (m_dropStaged.isEmpty())
    return;

  const QStringList staged = m_dropStaged;
  m_dropStaged.clear();

  // 这一刻才是“松手”，光标下的文件夹就是落点文件夹
  const QString target = folderPathUnderCursor();
  QPoint releasePoint = QCursor::pos();

  // 松手时读到的点不可信就退回锚点：不在任何屏幕里，或正好被夹在屏幕边线上
  if (m_dropAnchorValid) {
    bool edgeClamped = true;
    if (const QScreen *sc = QGuiApplication::screenAt(releasePoint)) {
      const QRect g = sc->geometry();
      edgeClamped = qAbs(releasePoint.x() - g.left()) <= 2 || qAbs(releasePoint.x() - g.right()) <= 2 ||
                    qAbs(releasePoint.y() - g.top()) <= 2 || qAbs(releasePoint.y() - g.bottom()) <= 2;
    }
    if (edgeClamped || (releasePoint - m_dropAnchor).manhattanLength() > 600) {
      qInfo("cross-drop: release %d,%d unusable, fall back to anchor %d,%d", releasePoint.x(), releasePoint.y(),
            m_dropAnchor.x(), m_dropAnchor.y());
      releasePoint = m_dropAnchor;
    }
  }
  m_dropAnchorValid = false;

  if (target.isEmpty())
    return;

  QStringList landed;
  for (const auto &from : staged) {
    const QString name = QFileInfo(from).fileName();
    QString to = QDir(target).absoluteFilePath(name);
    if (QFileInfo::exists(to)) {
      const QFileInfo info(from);
      const QString base = info.completeBaseName();
      const QString suffix = info.suffix().isEmpty() ? QString() : QStringLiteral(".") + info.suffix();
      for (int i = 2; i < 1000; ++i) {
        to = QDir(target).absoluteFilePath(QStringLiteral("%1 (%2)%3").arg(base).arg(i).arg(suffix));
        if (!QFileInfo::exists(to))
          break;
      }
    }
    if (!QFile::rename(from, to)) {
      if (QFile::copy(from, to)) {
        QFile::remove(from);
      } else {
        qWarning("cross-drop: move failed %s -> %s", qPrintable(from), qPrintable(to));
        landed << from;
        continue;
      }
    }
    landed << to;
  }

  QStringList names;
  QStringList absolute;
  for (const auto &p : landed) {
    names << QFileInfo(p).fileName();
    absolute << p;
  }
  qInfo("cross-drop: landed %d item(s) at %s", int(absolute.size()), qPrintable(target));

  // 摆图标走 Shell COM 的 SelectAndPositionItems，同步调用会把 GUI 线程卡住一两秒。
  // 这里延后 150ms 再做：先让投放流程和光标状态收尾，再动 Shell，不去干扰跨屏判定。
  // （V3.43 把它放后台线程 + 进入边缘时挪光标，反而把整个投放打断，已回退。）
  const QString placeDir = target;
  const QStringList placeNames = names;
  const QPoint placePoint = releasePoint;
  // 摆图标走 Shell COM 的 SelectAndPositionItems。V3.48 曾把它挪到后台线程，实测
  // 反而让 placed=0（图标摆不到松手位置），这里回到主线程同步调用，保证能摆对。
  QTimer::singleShot(150, this, [placeDir, placeNames, placePoint] {
    const bool placed = placeItemsAtPoint(placeDir, placeNames, placePoint);
    qInfo("cross-drop: placed=%d at %s", int(placed), qPrintable(placeDir));
  });
}

bool FileTransfer::askReceivePermission(const QString &batchKey, const QString &sender, const QString &label, qint64 size)
{
  QMessageBox box(m_dialogParent);
  box.setIcon(QMessageBox::Question);
  box.setWindowTitle(tr("接收文件"));
  box.setText(tr("「%1」想把以下内容传给你：").arg(sender));
  box.setInformativeText(
      tr("%1\n大小：%2\n\n点「接收」保存到默认接收文件夹；也可以点「选择文件夹…」换一个位置并记住它。")
          .arg(label, QLocale().formattedDataSize(size))
  );

  auto *acceptButton = box.addButton(tr("接收"), QMessageBox::AcceptRole);
  auto *chooseButton = box.addButton(tr("选择文件夹…"), QMessageBox::ActionRole);
  box.addButton(tr("拒绝"), QMessageBox::RejectRole);
  if (auto *defaultButton = qobject_cast<QPushButton *>(acceptButton))
    box.setDefaultButton(defaultButton);
  box.exec();

  auto *clicked = box.clickedButton();
  if (clicked == acceptButton) {
    m_batches[batchKey].baseDir = currentBaseDir();
    return true;
  }
  if (clicked == chooseButton) {
    const QString dir = QFileDialog::getExistingDirectory(
        m_dialogParent, tr("选择接收文件夹"), currentBaseDir(), QFileDialog::ShowDirsOnly
    );
    if (dir.isEmpty())
      return false;
    Settings::setValue(QStringLiteral("gui/receiveDir"), dir);
    m_batches[batchKey].baseDir = dir;
    return true;
  }
  return false;
}

void FileTransfer::resumeBatch(const QString &batchKey)
{
  Q_UNUSED(batchKey)
  // 被挂起的连接都停在 Header 阶段之前，重新走一遍解析即可；
  // 已决定接收的会直接落盘，已拒绝的会在解析时被释放。
  const auto sockets = m_receivers.keys();
  for (auto *socket : sockets) {
    auto *st = m_receivers.value(socket, nullptr);
    if (!st || st->phase == RecvState::Phase::Payload)
      continue;
    onReadyRead(socket);
  }

  // 对端已经断开、又没能把数据收全的连接，在这里统一收尾（只清理 peerClosed 的）
  const auto leftovers = m_receivers.keys();
  for (auto *socket : leftovers) {
    auto *st = m_receivers.value(socket, nullptr);
    if (st && st->peerClosed)
      cleanupReceiver(socket);
  }
}

void FileTransfer::processAskQueue()
{
  if (m_dialogActive)
    return;

  while (!m_askQueue.isEmpty()) {
    const QString key = m_askQueue.takeFirst();
    const auto found = m_batches.find(key);
    if (found == m_batches.end() || found->decision != 0)
      continue;

    const QString sender = found->sender;
    const QString label = found->label;
    const qint64 size = found->size;

    m_dialogActive = true;
    const bool accepted = askReceivePermission(key, sender, label, size);
    m_dialogActive = false;

    const auto again = m_batches.find(key);
    if (again == m_batches.end())
      continue;
    again->decision = accepted ? 1 : 2;
    resumeBatch(key);
  }
}

void FileTransfer::cleanupReceiver(QTcpSocket *socket)
{
  auto *st = m_receivers.take(socket);
  if (st) {
    if (st->file) {
      st->file->close();
      st->file->remove();
      delete st->file;
      st->file = nullptr;
    }
    delete st;
  }
  if (socket)
    socket->deleteLater();
}

void FileTransfer::ensureRecvDir()
{
  QDir().mkpath(receiveDir());
}

bool FileTransfer::start(quint16 port)
{
  if (m_server)
    return m_server->isListening();

  m_server = new QTcpServer(this);
  // 七谷修复：文件传输是局域网直连，禁止继承 Windows 系统代理。
  // Qt6 默认 DefaultProxy 会读取系统代理（如 127.0.0.1:7897），
  // 当代理类型不支持原始 TCP 时，connectToHost 会在本地直接报
  // "The proxy type is invalid for this operation"，文件一个字节都发不出去。
  m_server->setProxy(QNetworkProxy::NoProxy);
  if (!m_server->listen(QHostAddress::Any, port)) {
    qWarning("file transfer: cannot listen on %u: %s", port, qPrintable(m_server->errorString()));
    m_server->deleteLater();
    m_server = nullptr;
    return false;
  }

  connect(m_server, &QTcpServer::newConnection, this, &FileTransfer::onNewConnection);
  qInfo("file transfer: listening on %u", port);
  return true;
}

bool FileTransfer::isListening() const
{
  return m_server && m_server->isListening();
}

quint16 FileTransfer::port() const
{
  return m_server ? m_server->serverPort() : kDefaultPort;
}

// ---------------------------------------------------------------- 发送

void FileTransfer::sendFiles(const QStringList &paths, const QString &host, quint16 port, bool forClipboard, bool forDesktopDrop)
{
  QList<SendEntry> entries;
  QStringList roots;

  for (const auto &raw : paths) {
    const QFileInfo info(raw);
    if (!info.exists())
      continue;
    if (info.isFile()) {
      entries.append({info.absoluteFilePath(), info.fileName()});
      roots << info.fileName();
    } else if (info.isDir()) {
      roots << info.fileName();
      collectDir(info.absoluteFilePath(), info.fileName(), entries, 0);
    }
  }

  if (entries.isEmpty()) {
    Q_EMIT sendFinished(false, tr("没有可发送的文件"));
    return;
  }

  m_pendingSends = entries.size();
  m_failedSends = 0;
  m_pendingNames.clear();
  for (const auto &entry : entries)
    m_pendingNames << entry.abs;

  const QString batch = QUuid::createUuid().toString(QUuid::WithoutBraces);

  QJsonArray rootsArray;
  for (const auto &root : roots)
    rootsArray.append(root);

  for (const auto &entry : entries) {
    auto *socket = new QTcpSocket(this);
    // 局域网文件通道直连，必须显式关闭代理（须在 connectToHost 之前）
    socket->setProxy(QNetworkProxy::NoProxy);
    auto *state = new SendState;

    QFile *file = new QFile(entry.abs);
    if (!file->open(QIODevice::ReadOnly)) {
      --m_pendingSends;
      ++m_failedSends;
      m_lastError = tr("无法读取 %1").arg(QFileInfo(entry.abs).fileName());
      delete file;
      delete state;
      socket->deleteLater();
      continue;
    }

    state->file = file;
    state->name = QFileInfo(entry.abs).fileName();
    state->size = file->size();

    QCryptographicHash hasher(QCryptographicHash::Sha256);
    hasher.addData(file);
    state->hash = hasher.result().toHex();
    file->seek(0);

    QJsonObject header;
    header.insert(QStringLiteral("name"), state->name);
    header.insert(QStringLiteral("size"), double(state->size));
    header.insert(QStringLiteral("sha256"), QString::fromLatin1(state->hash));
    header.insert(QStringLiteral("rel"), entry.rel);
    header.insert(QStringLiteral("roots"), rootsArray);
    header.insert(QStringLiteral("clip"), forClipboard);
    header.insert(QStringLiteral("drop"), forDesktopDrop);
    header.insert(QStringLiteral("batch"), batch);

    const auto json = QJsonDocument(header).toJson(QJsonDocument::Compact);
    state->preamble.reserve(8 + json.size());
    state->preamble.append(kMagic, 4);
    const quint32 len = quint32(json.size());
    state->preamble.append(char((len >> 24) & 0xFF));
    state->preamble.append(char((len >> 16) & 0xFF));
    state->preamble.append(char((len >> 8) & 0xFF));
    state->preamble.append(char(len & 0xFF));
    state->preamble.append(json);

    m_senders.insert(socket, state);

    connect(socket, &QTcpSocket::connected, this, [this, socket] { pumpSend(socket); });
    connect(socket, &QTcpSocket::bytesWritten, this, [this, socket](qint64) { pumpSend(socket); });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
      finishSend(socket, false, socket->errorString());
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
      if (m_senders.contains(socket))
        finishSend(socket, true, QString());
    });

    socket->connectToHost(host, port);
  }
}

void FileTransfer::pumpSend(QTcpSocket *socket)
{
  auto *state = m_senders.value(socket, nullptr);
  if (!state || state->finished)
    return;

  while (socket->bytesToWrite() < kSendBlock) {
    if (state->preambleSent < state->preamble.size()) {
      const qint64 n = socket->write(
          state->preamble.constData() + state->preambleSent,
          state->preamble.size() - state->preambleSent
      );
      if (n <= 0)
        return;
      state->preambleSent += n;
      continue;
    }

    if (state->sent >= state->size) {
      socket->disconnectFromHost();
      return;
    }

    const QByteArray block = state->file->read(kSendBlock);
    if (block.isEmpty()) {
      socket->disconnectFromHost();
      return;
    }
    const qint64 n = socket->write(block);
    if (n <= 0)
      return;
    state->sent += n;
    Q_EMIT sendProgress(state->name, state->sent, state->size);
    if (socket->bytesToWrite() > 0)
      return;
  }
}

void FileTransfer::finishSend(QTcpSocket *socket, bool ok, const QString &message)
{
  auto *state = m_senders.take(socket);
  if (!state)
    return;
  state->finished = true;
  if (state->file) {
    state->file->close();
    delete state->file;
  }
  delete state;

  socket->deleteLater();

  --m_pendingSends;
  if (!ok) {
    ++m_failedSends;
    if (!message.isEmpty())
      m_lastError = message;
  }

  if (m_pendingSends <= 0) {
    m_pendingSends = 0;
    if (m_failedSends == 0)
      Q_EMIT sendFinished(true, tr("已发送 %1 个文件").arg(m_pendingNames.size()));
    else
      Q_EMIT sendFinished(false, m_lastError.isEmpty() ? tr("发送失败") : m_lastError);
  }
}

// ---------------------------------------------------------------- 接收

void FileTransfer::onNewConnection()
{
  while (m_server && m_server->hasPendingConnections()) {
    auto *socket = m_server->nextPendingConnection();
    socket->setProxy(QNetworkProxy::NoProxy);
    auto *state = new RecvState;
    m_receivers.insert(socket, state);

    connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
      auto *st = m_receivers.value(socket, nullptr);
      if (!st) {
        socket->deleteLater();
        return;
      }
      // 发送端推完数据就立刻断开，此时可能还在等用户点「接收」：
      // 不能在这里 delete 状态，否则弹窗回来后就会用到已释放的内存（V2.0 闪退的根因）。
      st->peerClosed = true;
      if (st->file) {
        st->file->close();
        st->file->remove();
        delete st->file;
        st->file = nullptr;
      }

      const QString key = st->batch.isEmpty() ? QStringLiteral("-") : st->batch;
      const auto batch = m_batches.value(key);
      if (batch.decision == 0 || batch.asking)
        return; // 等询问结果 / 弹窗还没回来，数据留在 buffer 里

      cleanupReceiver(socket);
    });
  }
}

void FileTransfer::onReadyRead(QTcpSocket *socket)
{
  auto *st = m_receivers.value(socket, nullptr);
  if (!st)
    return;

  st->buffer.append(socket->readAll());

  while (true) {
    if (st->phase == RecvState::Phase::Magic) {
      if (st->buffer.size() < 4)
        return;
      if (memcmp(st->buffer.constData(), kMagic, 4) != 0) {
        qWarning("file transfer: bad magic, dropping connection");
        socket->abort();
        return;
      }
      st->buffer.remove(0, 4);
      st->phase = RecvState::Phase::HeaderLength;
    }

    if (st->phase == RecvState::Phase::HeaderLength) {
      if (st->buffer.size() < 4)
        return;
      const auto *p = reinterpret_cast<const unsigned char *>(st->buffer.constData());
      st->headerLength = (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
      st->buffer.remove(0, 4);
      if (st->headerLength == 0 || st->headerLength > 64 * 1024) {
        qWarning("file transfer: bad header length %u", st->headerLength);
        cleanupReceiver(socket);
        return;
      }
      st->phase = RecvState::Phase::Header;
    }

    if (st->phase == RecvState::Phase::Header) {
      if (quint32(st->buffer.size()) < st->headerLength)
        return;

      // 先解析一份临时结果（不消费缓冲区），以便决定是否需要询问用户
      const auto previewObj = QJsonDocument::fromJson(st->buffer.left(int(st->headerLength))).object();
      const QString previewName = QFileInfo(previewObj.value(QStringLiteral("name")).toString()).fileName();
      const qint64 previewSize = qint64(previewObj.value(QStringLiteral("size")).toDouble());
      const QString previewRel = previewObj.value(QStringLiteral("rel")).toString();
      const QString previewBatch = previewObj.value(QStringLiteral("batch")).toString();
      QStringList previewRoots;
      const QJsonArray previewRootsArray = previewObj.value(QStringLiteral("roots")).toArray();
      for (const QJsonValue &value : previewRootsArray)
        previewRoots << value.toString();

      if (previewName.isEmpty() || previewSize < 0) {
        cleanupReceiver(socket);
        return;
      }

      const QString batchKey = previewBatch.isEmpty() ? QStringLiteral("-") : previewBatch;
      const bool previewClip = previewObj.value(QStringLiteral("clip")).toBool();
      const bool previewDrop = previewObj.value(QStringLiteral("drop")).toBool();

      // 同一批的第一份文件到达时决定「要不要问用户」
      if (m_batches.value(batchKey).decision == 0) {
        if (previewClip || previewDrop) {
          // 复制粘贴 / 跨屏拖放：都不问，直接收
          //  - 复制粘贴：落到默认接收目录，收完写回剪贴板，Ctrl+V 直接粘
          //  - 跨屏拖放：直接落到本机桌面，等于“拖到另一块屏幕的桌面上”
          auto &info = m_batches[batchKey];
          info.decision = 1;
          info.asking = false;
          if (info.origRoots.isEmpty())
            info.origRoots = previewRoots;
          if (info.baseDir.isEmpty())
            info.baseDir = previewDrop ? stagingDir(batchKey) : currentBaseDir();
          if (previewDrop) {
            // 落点文件夹要到“对端松手那一刻”才知道，先收进暂存目录
            QDir().mkpath(info.baseDir);
          }
        } else {
          auto &info = m_batches[batchKey];
          if (info.origRoots.isEmpty())
            info.origRoots = previewRoots;

          QString label = previewName;
          if (previewRoots.size() > 1)
            label = tr("%1 等 %2 项").arg(previewRoots.first()).arg(previewRoots.size());
          else if (!previewRoots.isEmpty())
            label = previewRoots.first();

          info.sender = socket->peerAddress().toString();
          info.label = label;
          info.size = previewSize;

          // 先把这个批次标在该连接上，断连保护逻辑才认得出它还在等决定
          st->batch = batchKey;
          st->name = previewName;
          st->size = previewSize;
          st->rel = previewRel;
          st->roots = previewRoots;

          if (!info.asking) {
            info.asking = true;
            m_askQueue << batchKey;
            QTimer::singleShot(0, this, [this] { processAskQueue(); });
          }
          return; // 一律退出，等用户决定后由 resumeBatch 重新驱动解析
        }
      }

      if (m_batches.value(batchKey).decision == 2) {
        cleanupReceiver(socket);
        return;
      }

      const auto json = st->buffer.left(int(st->headerLength));
      st->buffer.remove(0, int(st->headerLength));

      const auto obj = QJsonDocument::fromJson(json).object();
      st->name = previewName;
      st->size = previewSize;
      st->expectedHash = obj.value(QStringLiteral("sha256")).toString();
      st->rel = previewRel;
      st->clip = obj.value(QStringLiteral("clip")).toBool();
      st->drop = obj.value(QStringLiteral("drop")).toBool();
      st->batch = previewBatch;
      st->roots = previewRoots;

      ensureRecvDir();

      const QString baseDir = m_batches.value(batchKey).baseDir.isEmpty() ? currentBaseDir() : m_batches.value(batchKey).baseDir;

      QString target;
      st->rootIndex = -1;
      if (!st->rel.isEmpty() && !st->roots.isEmpty()) {
        BatchInfo &info = m_batches[batchKey];
        if (info.origRoots.isEmpty())
          info.origRoots = st->roots;
        if (info.actualRoots.isEmpty()) {
          for (const auto &root : st->roots)
            info.actualRoots << uniqueBaseName(baseDir, root);
        }

        QStringList parts = st->rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.isEmpty()) {
          cleanupReceiver(socket);
          return;
        }
        const QString first = parts.takeFirst();
        st->rootIndex = int(info.origRoots.indexOf(first));
        const QString rootName =
            (st->rootIndex >= 0 && st->rootIndex < info.actualRoots.size()) ? info.actualRoots.at(st->rootIndex) : first;

        QString relative = rootName;
        if (!parts.isEmpty())
          relative += QLatin1Char('/') + parts.join(QLatin1Char('/'));
        target = QDir(baseDir).absoluteFilePath(relative);
      } else {
        target = QDir(baseDir).absoluteFilePath(uniqueBaseName(baseDir, st->name));
      }

      QDir().mkpath(QFileInfo(target).absolutePath());

      st->file = new QFile(target);
      if (!st->file->open(QIODevice::WriteOnly)) {
        Q_EMIT notification(tr("接收失败"), tr("无法写入 %1").arg(target));
        delete st->file;
        st->file = nullptr;
        cleanupReceiver(socket);
        return;
      }
      st->phase = RecvState::Phase::Payload;
    }

    if (st->phase == RecvState::Phase::Payload) {
      if (st->buffer.isEmpty()) {
        // 对端已断开、数据又不全，直接丢弃这条半截文件
        if (st->peerClosed)
          cleanupReceiver(socket);
        return;
      }
      const qint64 remaining = st->size - st->received;
      const qint64 take = qMin<qint64>(remaining, st->buffer.size());
      st->file->write(st->buffer.constData(), take);
      st->buffer.remove(0, int(take));
      st->received += take;

      if (st->received >= st->size) {
        st->file->flush();
        st->file->close();
        const auto path = st->file->fileName();
        const bool clip = st->clip;
        const bool drop = st->drop;
        const QString batch = st->batch;
        const int rootIndex = st->rootIndex;
        const bool peerClosed = st->peerClosed;

        bool ok = true;
        if (!st->expectedHash.isEmpty()) {
          QFile check(path);
          if (check.open(QIODevice::ReadOnly)) {
            QCryptographicHash hasher(QCryptographicHash::Sha256);
            hasher.addData(&check);
            ok = QString::fromLatin1(hasher.result().toHex()) == st->expectedHash;
            check.close();
          }
        }

        delete st->file;
        st->file = nullptr;
        m_receivers.remove(socket);
        delete st;

        if (!ok) {
          QFile::remove(path);
          Q_EMIT notification(tr("接收失败"), tr("校验不通过，文件已丢弃"));
          if (!peerClosed)
            socket->disconnectFromHost();
          socket->deleteLater();
          return;
        }

        if (clip) {
          auto it = m_batches.find(batch.isEmpty() ? QStringLiteral("-") : batch);
          if (it != m_batches.end()) {
            QString top = path;
            if (rootIndex >= 0 && rootIndex < it->actualRoots.size()) {
              const QString base = it->baseDir.isEmpty() ? currentBaseDir() : it->baseDir;
              top = QDir(base).absoluteFilePath(it->actualRoots.at(rootIndex));
            }
            if (!it->topPaths.contains(top)) {
              it->topPaths << top;
              Q_EMIT clipFilesReady(it->topPaths);
            }
          }
        } else {
          if (drop) {
            // 等“松手”那一刻，把文件挪到对端光标下的文件夹，并把图标摆到松手处
            scheduleDropPlacement(path);
          }
          Q_EMIT receiveFinished(path);
        }

        if (!peerClosed)
          socket->disconnectFromHost();
        socket->deleteLater();
        return;
      }
      if (!st->buffer.isEmpty())
        continue;
      if (st->peerClosed)
        cleanupReceiver(socket);
      return;
    }
  }
}

} // namespace deskflow::gui
