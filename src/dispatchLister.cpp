// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

#include "dispatchLister.h"

#include <expected>
#include <generator>

#include <QCborStreamReader>
#include <QtConcurrentRun>

#include <KNarrow>

#include "fileTree.h"
#include "filelight_debug.h"

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

namespace
{

QDebug operator<<(QDebug debug, const WalkerBlock &b)
{
    QDebugStateSaver saver(debug);
    debug.nospace() << "WalkerBlock(path=" << b.path << ", entries=[";
    for (const auto &entry : b.entries) {
        debug.nospace() << "{name=" << entry.name << ", isSkippable=" << entry.isSkippable << ", isDuplicate=" << entry.isDuplicate << ", isDir=" << entry.isDir
                        << ", isFile=" << entry.isFile << ", size=" << entry.size << "}, ";
    }
    debug.nospace() << "])";

    return debug;
}

[[nodiscard]] QString folderKey(const QString &path)
{
    const QString cleaned = QDir::cleanPath(path);
    return cleaned.endsWith(u'/') ? cleaned : cleaned + u'/';
}

[[nodiscard]] QString lastComponent(const QString &key)
{
    // The folder's own component of a key, including the trailing slash, e.g. "b/" for "/a/b/".
    return key.mid(key.lastIndexOf(u'/', -2) + 1);
}

[[nodiscard]] QString parentKeyOf(const QString &key)
{
    return key.left(key.lastIndexOf(u'/', -2) + 1);
}

// This is our shared buffer for keys. It is used to avoid repeat allocation of buffers we know will not
// exceed a given size. This is even over-sized for the intended use case just to make sure we never hit the cap.
constexpr auto KEY_BUFFER_SIZE = 256;

class BlockReader
{
public:
    explicit BlockReader(const QByteArray &data)
        : reader(data)
    {
    }

    [[nodiscard]] std::expected<QByteArrayView, QCborError> readKey(QSpan<char> &keySpan)
    {
        // We take the keyspan as incoming argument so they caller has to allocate it and we don't thrash one key
        // with another key unexpectedly.

        qsizetype offset = 0;
        while (true) {
            auto subspan = keySpan.subspan(offset);
            const auto result = reader.readStringChunk(subspan.data(), subspan.size());
            if (result.status == QCborStreamReader::Error) {
                return std::unexpected(reader.lastError()); // corrupt stream?
            }
            offset += result.data;
            if (result.status == QCborStreamReader::EndOfString) {
                break;
            }
        }

        return QByteArrayView(keySpan.data(), offset);
    }

    [[nodiscard]] std::expected<quint64, QCborError> readU64()
    {
        if (!reader.isUnsignedInteger()) {
            return std::unexpected(reader.lastError());
        }
        const quint64 value = reader.toUnsignedInteger();
        reader.next();
        return value;
    }

    [[nodiscard]] std::expected<bool, QCborError> readBool()
    {
        if (!reader.isBool()) {
            return std::unexpected(reader.lastError());
        }
        const bool value = reader.toBool();
        reader.next();
        return value;
    }

    [[nodiscard]] std::expected<WalkerEntry, QCborError> readEntry()
    {
        if (!reader.isMap() || !reader.enterContainer()) {
            return std::unexpected(reader.lastError());
        }

        // We use Qt types here so they have qsizetype and we don't need to cast between size_t and qsizetype.
        thread_local QVarLengthArray<char, KEY_BUFFER_SIZE> s_keyBuffer(KEY_BUFFER_SIZE);
        thread_local QSpan<char> s_keySpan{s_keyBuffer};

        WalkerEntry entry;
        while (reader.hasNext()) {
            if (!reader.isString()) {
                return std::unexpected(reader.lastError()); // map keys are always text strings on our wire
            }

            auto expectedKey = readKey(s_keySpan);
            if (!expectedKey) {
                return std::unexpected(expectedKey.error());
            }

            const QByteArrayView key = *expectedKey;
            if (key == "name"_ba) {
                // raw UTF-8 bytes, no validation; the walker lossily converts OS names and the
                // receiver only forwards them as bytes anyway
                entry.name = reader.readAllUtf8String();
            } else if (key == "isSkippable"_ba) {
                auto expectedBool = readBool();
                if (!expectedBool) {
                    return std::unexpected(expectedBool.error());
                }
                entry.isSkippable = *expectedBool;
            } else if (key == "isDuplicate"_ba) {
                auto expectedBool = readBool();
                if (!expectedBool) {
                    return std::unexpected(expectedBool.error());
                }
                entry.isDuplicate = *expectedBool;
            } else if (key == "isDir"_ba) {
                auto expectedBool = readBool();
                if (!expectedBool) {
                    return std::unexpected(expectedBool.error());
                }
                entry.isDir = *expectedBool;
            } else if (key == "isFile"_ba) {
                auto expectedBool = readBool();
                if (!expectedBool) {
                    return std::unexpected(expectedBool.error());
                }
                entry.isFile = *expectedBool;
            } else if (key == "size"_ba) {
                auto expectedSize = readU64();
                if (!expectedSize) {
                    return std::unexpected(expectedSize.error());
                }
                entry.size = *expectedSize;
            } else {
                qCCritical(FILELIGHT_LOG) << "Unknown key in entry:" << key;
                reader.next(); // skip unknown value
            }
        }
        if (!reader.leaveContainer()) {
            return std::unexpected(reader.lastError());
        }
        return entry;
    }

    [[nodiscard]] std::expected<WalkerBlock, QCborError> readBlock()
    {
        if (!reader.isMap() || !reader.enterContainer()) {
            return std::unexpected(reader.lastError());
        }

        // We use Qt types here so they have qsizetype and we don't need to cast between size_t and qsizetype.
        thread_local QVarLengthArray<char, KEY_BUFFER_SIZE> s_keyBuffer(KEY_BUFFER_SIZE);
        thread_local QSpan<char> s_keySpan(s_keyBuffer);

        WalkerBlock block;
        while (reader.hasNext()) {
            if (!reader.isString()) {
                return std::unexpected(reader.lastError());
            }

            auto expectedKey = readKey(s_keySpan);
            if (!expectedKey) {
                return std::unexpected(expectedKey.error());
            }

            auto &key = *expectedKey;
            if (key == "path"_ba) {
                block.path = reader.readAllString();
            } else if (key == "entries"_ba) {
                auto expectedEntryCount = KNarrow::expectingNarrow<qsizetype>(reader.isLengthKnown() ? reader.length() : 0);
                if (!reader.isArray() || !reader.enterContainer()) {
                    return std::unexpected(reader.lastError());
                }
                // Clamp in case the value is bogus
                constexpr auto MAX_EXPECTED_ENTRIES = 4098;
                block.entries.reserve(std::min<qsizetype>(expectedEntryCount.value_or(0), MAX_EXPECTED_ENTRIES));
                while (reader.hasNext()) {
                    auto expectedEntry = readEntry();
                    if (!expectedEntry) {
                        return std::unexpected(expectedEntry.error());
                    }
                    block.entries.append(*expectedEntry);
                }
                reader.leaveContainer();
            } else {
                qCCritical(FILELIGHT_LOG) << "Unknown key in block:" << key;
                reader.next(); // skip unknown value
            }
        }
        if (!reader.leaveContainer()) {
            return std::unexpected(reader.lastError());
        }
        return block;
    }

    [[nodiscard]] std::generator<const WalkerBlock &> parseChunk()
    {
        bool ok = true;
        while (ok && reader.isValid()) {
            if (!reader.isArray() || !reader.enterContainer()) {
                ok = false;
                break;
            }
            while (reader.hasNext()) {
                auto expectedBlock = readBlock();
                if (!expectedBlock) {
                    ok = false;
                    break;
                }
                co_yield *expectedBlock;
            }
            if (!ok) {
                break;
            }
            reader.leaveContainer();
            reader.reparse(); // preparse the next root item (no-op at the end of the chunk)
        }
#warning TODO: handle reader errors more gracefully and especially use the unexpected from inside the call chain
        const QCborError error = reader.lastError();
        if (error != QCborError::NoError && error != QCborError::EndOfFile) {
            qCCritical(FILELIGHT_LOG) << "DispatchLister: stream chunk is not valid CBOR:" << error;
        }
    }

private:
    QCborStreamReader reader;
};

} // namespace

DispatchLister::DispatchLister(const QString &rootPath, const QDBusObjectPath &path, const QDBusConnection &connection, QObject *parent)
    : QObject(parent)
    , m_walker(QString{}, path.path(), connection)
    , m_rootKey(folderKey(rootPath))
{
    // Seal the current stream pipe every 32 ms and take the next one: this chunks the
    // stream and paces the progress updates.
    // We do this here because it is essentially the GUI update rate that gives us cadence.
    // It is also much simpler to chunk-on-interrupt instead of trying to chunk on the backend,
    // it'd have to consider backpressure and all sorts of nonesense.
    auto snapshotTimer = new QTimer(this);
    snapshotTimer->setInterval(32ms);
    connect(snapshotTimer, &QTimer::timeout, this, [this] {
        if (m_nextWatcher.has_value()) { // still waiting on last one
            return;
        }
        readPipe(m_walker.Next());
    });
    snapshotTimer->start();
}

void DispatchLister::start()
{
    m_benchmarkTimer.start();
    connect(&m_walker, &OrgKdeFilelightWalkerInterface::Error, this, [](int code, const QString &message) {
        qCCritical(FILELIGHT_LOG) << "Walker error:" << code << message;
    });
    readPipe(m_walker.Start());
}

bool DispatchLister::isFinished() const
{
    return m_finished;
}

std::shared_ptr<Folder> DispatchLister::root() const
{
    return m_root;
}

std::pair<quint32, quint64> DispatchLister::handleBlock(const WalkerBlock &block)
{
    quint32 count = 0;
    quint64 size = 0;

    auto key = folderKey(block.path);
    auto folder = m_folders.value(key);
    if (!folder) {
        // The block may arrive before the parent's block; the folder's display name is its
        // last path component with a trailing slash, or the full path for the root (Folder
        // names are partial paths with a trailing separator, e.g. 'boot/').
        auto isRoot = key == m_rootKey;
        auto name = isRoot ? key : lastComponent(key);
        folder = std::make_shared<Folder>(name.toUtf8().constData());
        m_folders.insert(key, folder);
        if (isRoot) {
            m_root = folder;
        }
    }

    for (const auto &entry : block.entries) {
        auto counted = !entry.isSkippable && !entry.isDuplicate;
        if (counted) {
            ++count;
            size += entry.size;
        }
        if (entry.isDir) {
            const QString childKey = folderKey(key + QString::fromUtf8(entry.name));
            if (!m_folders.contains(childKey)) {
                auto dirName = entry.name;
                if (!dirName.endsWith('/')) {
                    dirName += '/';
                }
                auto subfolder = std::make_shared<Folder>(dirName.constData());
                m_folders.insert(childKey, subfolder);
            }
        } else {
            folder->append(entry.name.constData(), counted ? entry.size : 0);
        }
    }

    return {count, size};
}

void DispatchLister::readPipe(const QDBusPendingReply<QDBusUnixFileDescriptor> &reply)
{
    m_nextWatcher = new QDBusPendingCallWatcher(reply, this);
    connect(m_nextWatcher.value(), &QDBusPendingCallWatcher::finished, this, [this, reply]() {
        m_nextWatcher.value()->deleteLater();
        m_nextWatcher.reset();

        if (reply.isError()) {
            if (reply.error().type() == QDBusError::Disconnected && reply.error().message() == "org.kde.filelight.walker.Finished"_L1) {
                // Assemble the final folder tree.
                QMutexLocker locker(&m_mutex);

                Q_ASSERT(m_root);
                QList<QString> keys = m_folders.keys();
                std::ranges::stable_sort(keys, std::greater{});
                for (const auto &key : std::as_const(keys)) {
                    if (key == m_rootKey) {
                        continue;
                    }
                    auto parent = m_folders.value(parentKeyOf(key));
                    if (!parent) {
                        qWarning() << "DispatchLister: no parent folder for" << key << "; dropping it";
                        continue;
                    }
                    parent->append(m_folders.value(key));
                }
                // Sort every folder's children by size, like LocalLister does when a scan completes.
                for (auto &folder : m_folders) {
                    std::ranges::stable_sort(folder->files, std::greater{}, &File::size);
                }
                m_folders.clear();

                qCDebug(FILELIGHT_LOG) << "DispatchLister finished in" << m_benchmarkTimer.elapsed() << "ms.";
                m_finished = true;
                Q_EMIT finished();
                return;
            }

            qCWarning(FILELIGHT_LOG) << "Walker start error:" << reply.error().message();
            return;
        }
        onNextPipe(reply.value().takeFileDescriptor());
    });
}

void DispatchLister::onNextPipe(int fd)
{
    m_readerFuture = QtConcurrent::run([this, fd] {
        QMutexLocker locker(&m_mutex);

        const QByteArray chunk = [fd] {
            QFile file;
            if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
                qCWarning(FILELIGHT_LOG) << "Failed to open pipe for reading.";
                return QByteArray();
            }
            return file.readAll();
        }();
        if (!chunk.isEmpty()) {
            quint32 count = 0; // counted files in this chunk
            quint64 size = 0U; // their size
            BlockReader reader(chunk);
            for (const auto &block : reader.parseChunk()) {
                const auto [blockCount, blockSize] = handleBlock(block);
                count += blockCount;
                size += blockSize;
            }
            Q_EMIT next(count, size);
        }
    });
}
