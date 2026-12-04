// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

#pragma once

#include <QFuture>
#include <QMutex>

#include "org.kde.filelight.walker.h"

class Folder;
struct WalkerBlock;

struct WalkerEntry {
    QByteArray name; // raw UTF-8 from the wire; only forwarded as bytes
    bool isSkippable = false;
    bool isDuplicate = false;
    bool isDir = false;
    bool isFile = false;
    quint64 size = 0; // stat size; the receiver zeroes it for skippable/duplicate nodes
};

struct WalkerBlock {
    QString path; // full path of the listed directory; the root block carries the walked path
    QList<WalkerEntry> entries;
};

class DispatchLister : public QObject
{
    Q_OBJECT
public:
    explicit DispatchLister(const QString &rootPath, const QDBusObjectPath &path, const QDBusConnection &connection, QObject *parent = nullptr);

    void start();
    [[nodiscard]] bool isFinished() const;
    [[nodiscard]] std::shared_ptr<Folder> root() const;

Q_SIGNALS:
    void finished();
    void next(quint32 count, quint64 size);

private:
    [[nodiscard]] std::pair<quint32, quint64> handleBlock(const WalkerBlock &block);
    void readPipe(const QDBusPendingReply<QDBusUnixFileDescriptor> &reply);
    void onNextPipe(int fd);

    QElapsedTimer m_benchmarkTimer;

    OrgKdeFilelightWalkerInterface m_walker;
    std::optional<QFuture<void>> m_readerFuture;

    QString m_rootKey;
    bool m_finished = false;
    std::optional<QDBusPendingCallWatcher *> m_nextWatcher; // only set when we are currently waiting

    QMutex m_mutex; // guards m_folders and m_root
    QHash<QString, std::shared_ptr<Folder>> m_folders;
    std::shared_ptr<Folder> m_root; // initially null
};
