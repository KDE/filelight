/***********************************************************************
 * SPDX-FileCopyrightText: 2003-2004 Max Howell <max.howell@methylblue.com>
 * SPDX-FileCopyrightText: 2008-2009 Martin Sandsmark <martin.sandsmark@kde.org>
 * SPDX-FileCopyrightText: 2022 Harald Sitter <sitter@kde.org>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 ***********************************************************************/

#pragma once

#include <atomic>
#include <memory>

#include <QList>
#include <QMutex>
#include <QObject>
#include <QQmlEngine>

#include "localLister.h"
#include "remoteLister.h"

class Dispatch;
class DispatchLister;
class Folder;

namespace Filelight
{

class LocalLister;

class ScanManager : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    friend class LocalLister;
    friend class RemoteLister;

    Q_PROPERTY(bool running READ running NOTIFY runningChanged)

public:
    static ScanManager *instance();
    static ScanManager *create(QQmlEngine *qml, QJSEngine *js);

    explicit ScanManager(QObject *parent);
    ~ScanManager() override;

    bool start(const QUrl &path);
    bool running() const;

    Q_INVOKABLE int files() const
    {
        return m_files.loadRelaxed();
    }
    Q_INVOKABLE size_t totalSize() const
    {
        return m_totalSize.loadRelaxed();
    }

    void invalidateCacheFor(const QUrl &url);

public Q_SLOTS:
    bool abort();
    void emptyCache();
    void cacheTree(std::shared_ptr<Folder> folder);
    void foundCached(std::shared_ptr<Folder> folder);

Q_SIGNALS:
    void completed(std::shared_ptr<Folder> folder);
    void aboutToEmptyCache();
    void branchCacheHit(std::shared_ptr<Folder> tree);
    void runningChanged();
    void aborted();

private:
    /*! Find the given path in the cache. Returns a complete tree or nullptr if not found. */
    std::shared_ptr<Folder> findInCache(const QString &path);

    std::atomic_bool m_abort;
    QAtomicInt m_files;
    QAtomicInteger<size_t> m_totalSize;

    QMutex m_mutex;
    std::shared_ptr<LocalLister> m_thread;
    QList<std::shared_ptr<Folder>> m_cache;
    std::shared_ptr<RemoteLister> m_remoteLister;

#ifndef Q_OS_WINDOWS
    std::shared_ptr<Dispatch> m_dispatch;
    std::shared_ptr<DispatchLister> m_dispatchLister;
#endif

    Q_DISABLE_COPY_MOVE(ScanManager)
};
} // namespace Filelight
