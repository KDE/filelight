// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

#pragma once

#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusPendingReply>
#include <QObject>

#include "org.kde.filelight.walker.h"

class QDBusServer;
class QProcess;

class Dispatch : public QObject
{
    Q_OBJECT
public:
    explicit Dispatch(QObject *parent = nullptr);
    ~Dispatch() override;

    [[nodiscard]] bool isReady() const;

    [[nodiscard]] QDBusPendingReply<QDBusObjectPath> walk(const QString &path);

    [[nodiscard]] OrgKdeFilelightWalkerInterface *makeWalker(const QDBusObjectPath &path);

Q_SIGNALS:
    void ready();

private:
    QDBusServer *m_server;
    QProcess *m_process;
    std::optional<QDBusConnection> m_connection;
};
