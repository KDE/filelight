// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

#include "dispatch.h"

#include <QCoreApplication>
#include <QDBusServer>
#include <QDebug>
#include <QProcess>
#include <QStandardPaths>

#include "Config.h"
#include "filelight_debug.h"
#include "org.kde.filelight.dispatch.h"

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

Dispatch::Dispatch(QObject *parent)
    : QObject(parent)
    , m_server([this] -> QDBusServer * {
        auto server = new QDBusServer(this);
        connect(server, &QDBusServer::newConnection, this, [this](const QDBusConnection &connection) {
            Q_ASSERT(!m_connection.has_value()); // only one connection expected. gui to helper is a 1:1 relationship
            m_connection = connection;
            Q_EMIT ready();
        });
        return server;
    }())
    , m_process([this] -> QProcess * {
        // The dispatch binary lives next to the GUI binary; a dev override is possible via env.
        const auto binary = []() -> QString {
            if (const QString overrideBinary = qEnvironmentVariable("FILELIGHT_DISPATCH_BIN"); !overrideBinary.isEmpty()) {
                return overrideBinary;
            }
            return QCoreApplication::applicationDirPath() + u"/filelight-dispatch"_s;
        }();
        qCDebug(FILELIGHT_LOG) << "Using dispatch binary:" << binary;

        auto process = new QProcess(this);
        process->setProgram(binary);
        process->setProcessChannelMode(QProcess::ForwardedChannels); // keep our stdin pipe, forward the child's stderr
        connect(process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
            if (exitStatus != QProcess::NormalExit || exitCode != 0) {
                qCFatal(FILELIGHT_LOG) << "Dispatch process exited with code" << exitCode << "and status" << exitStatus << m_process->errorString();
            } else {
                qCDebug(FILELIGHT_LOG) << "Dispatch process exited successfully.";
            }
        });
        connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            qCFatal(FILELIGHT_LOG) << "Dispatch process error:" << error << m_process->errorString();
        });
        process->start();
        // Hand our server address over on stdin, then close the channel (the binary reads until EOF).
        process->write(m_server->address().toUtf8());
        process->closeWriteChannel();
        return process;
    }())
{
}

Dispatch::~Dispatch()
{
    m_process->disconnect(this); // no longer interested in your shenanigans
    m_process->kill();
    m_process->waitForFinished((250ms).count());
}

[[nodiscard]] bool Dispatch::isReady() const
{
    return m_connection.has_value();
}

[[nodiscard]] QDBusPendingReply<QDBusObjectPath> Dispatch::walk(const QString &path)
{
    OrgKdeFilelightDispatchInterface dispatch(QString{}, u"/org/kde/filelight/dispatch"_s, m_connection.value());
    const auto config = Config::instance();
    return dispatch.Walk(path, config->scanAcrossMounts, config->skipList, config->scanRemoteMounts);
}

OrgKdeFilelightWalkerInterface *Dispatch::makeWalker(const QDBusObjectPath &path)
{
    auto walker = new OrgKdeFilelightWalkerInterface(QString{}, path.path(), m_connection.value(), this);
    auto reply = walker->Start();
    auto watcher = new QDBusPendingCallWatcher(reply, this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [walker, watcher, reply]() {
        watcher->deleteLater();
        if (reply.isError()) {
            qCWarning(FILELIGHT_LOG) << "Walker start error:" << reply.error().message();
            return;
        }

        auto pipe = reply.value();
        QFile file;
        if (!file.open(pipe.takeFileDescriptor(), QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
            qCWarning(FILELIGHT_LOG) << "Failed to open pipe for reading.";
            return;
        }

        qDebug() << file.readLine();
        walker->Next();
    });
    return walker;
}
