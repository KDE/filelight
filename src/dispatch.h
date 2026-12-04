// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

#pragma once

#include <QObject>

class QDBusServer;
class QProcess;

class Dispatch : public QObject
{
    Q_OBJECT
public:
    explicit Dispatch(QObject *parent = nullptr);
    ~Dispatch() override;

private:
    QDBusServer *m_server;
    QProcess *m_process;
};
