/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "util/ziparchive.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <array>
#include <limits>
#include <QVector>
#include <QSet>
#include <QtEndian>

namespace qtox {
namespace {

constexpr quint32 SIG_LOCAL_FILE_HEADER = 0x04034b50;
constexpr quint32 SIG_CENTRAL_DIR_HEADER = 0x02014b50;
constexpr quint32 SIG_END_OF_CENTRAL_DIR = 0x06054b50;
constexpr quint16 METHOD_STORE = 0;
constexpr quint16 FLAG_UTF8 = 0x0800;
constexpr qint64 CHUNK_SIZE = 64 * 1024;

struct FileEntry
{
    QString name;              // zip 内相对路径，'/' 分隔
    quint16 dosTime = 0;
    quint16 dosDate = 0;
    bool isDir = false;
};

quint32 updateCrc(quint32 crc, const char* data, qint64 len)
{
    // 自动备份与手动导出可能同时首次使用 ZIP，查表初始化必须线程安全。
    static const auto table = [] {
        std::array<quint32, 256> values{};
        for (quint32 i = 0; i < values.size(); ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            values[i] = c;
        }
        return values;
    }();
    crc ^= 0xFFFFFFFFu;
    for (qint64 i = 0; i < len; ++i)
        crc = (crc >> 8) ^ table[(crc ^ static_cast<quint8>(data[i])) & 0xFF];
    return crc ^ 0xFFFFFFFFu;
}

void put16(QByteArray& out, quint16 v)
{
    out.append(static_cast<char>(v & 0xFF));
    out.append(static_cast<char>((v >> 8) & 0xFF));
}

void put32(QByteArray& out, quint32 v)
{
    out.append(static_cast<char>(v & 0xFF));
    out.append(static_cast<char>((v >> 8) & 0xFF));
    out.append(static_cast<char>((v >> 16) & 0xFF));
    out.append(static_cast<char>((v >> 24) & 0xFF));
}

void dosDateTime(const QDateTime& dt, quint16* dosTimeOut, quint16* dosDateOut)
{
    const QDateTime local = dt.toLocalTime();
    const int year = local.date().year();
    const quint16 date = static_cast<quint16>(((year - 1980) << 9) | (local.date().month() << 5)
                                             | local.date().day());
    const quint16 time = static_cast<quint16>((local.time().hour() << 11)
                                              | (local.time().minute() << 5)
                                              | (local.time().second() / 2));
    *dosTimeOut = time;
    *dosDateOut = date;
}

bool writeEntry(QIODevice& out, const FileEntry& entry, const QString& sourcePath, QByteArray* central)
{
    const QByteArray nameBytes = entry.name.toUtf8();
    if (nameBytes.size() > std::numeric_limits<quint16>::max()) return false;

    // 计算 CRC 与大小（store 方式：压缩后大小等于原始大小）
    quint32 crc = 0;
    quint64 size = 0;
    if (!entry.isDir) {
        QFile f(sourcePath);
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QByteArray buf;
        buf.resize(static_cast<int>(CHUNK_SIZE));
        qint64 r;
        while ((r = f.read(buf.data(), buf.size())) > 0) {
            crc = updateCrc(crc, buf.constData(), r);
            size += r;
            if (size > std::numeric_limits<quint32>::max()) return false;
        }
        if (r < 0) return false;
        f.close();
    }

    if (out.pos() > std::numeric_limits<quint32>::max()) return false;
    const quint32 localOffset = static_cast<quint32>(out.pos());
    QByteArray local;
    put32(local, SIG_LOCAL_FILE_HEADER);
    put16(local, 20);                       // version needed to extract
    put16(local, FLAG_UTF8);
    put16(local, METHOD_STORE);
    put16(local, entry.dosTime);
    put16(local, entry.dosDate);
    put32(local, crc);
    put32(local, static_cast<quint32>(size));   // compressed size
    put32(local, static_cast<quint32>(size));   // uncompressed size
    put16(local, static_cast<quint16>(nameBytes.size()));
    put16(local, 0);                        // extra field length
    local.append(nameBytes);
    if (out.write(local) != local.size()) {
        return false;
    }

    if (!entry.isDir) {
        QFile f(sourcePath);
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QByteArray buf;
        buf.resize(static_cast<int>(CHUNK_SIZE));
        qint64 r;
        quint64 copiedSize = 0;
        quint32 copiedCrc = 0;
        while ((r = f.read(buf.data(), buf.size())) > 0) {
            copiedSize += r;
            copiedCrc = updateCrc(copiedCrc, buf.constData(), r);
            if (copiedSize > size) return false;
            if (out.write(buf.constData(), r) != r) {
                f.close();
                return false;
            }
        }
        if (r < 0 || copiedSize != size || copiedCrc != crc) return false;
        f.close();
    }

    // 中央目录记录
    QByteArray cd;
    put32(cd, SIG_CENTRAL_DIR_HEADER);
    put16(cd, 0x0314);                      // version made by (Unix, 20)
    put16(cd, 20);                          // version needed to extract
    put16(cd, FLAG_UTF8);
    put16(cd, METHOD_STORE);
    put16(cd, entry.dosTime);
    put16(cd, entry.dosDate);
    put32(cd, crc);
    put32(cd, static_cast<quint32>(size));
    put32(cd, static_cast<quint32>(size));
    put16(cd, static_cast<quint16>(nameBytes.size()));
    put16(cd, 0);                           // extra field length
    put16(cd, 0);                           // comment length
    put16(cd, 0);                           // disk number start
    put16(cd, 0);                           // internal attributes
    put32(cd, entry.isDir ? 0x10u : 0u);    // external attributes (dir bit)
    put32(cd, localOffset);
    cd.append(nameBytes);
    central->append(cd);
    return true;
}

} // namespace

bool createFolderZip(const QString& folderPath, const QString& zipFilePath)
{
    QFileInfo folderInfo(folderPath);
    if (!folderInfo.isDir()) {
        return false;
    }

    QVector<FileEntry> entries;
    QVector<QString> sourcePaths;
    const QString topName = folderInfo.fileName();

    // 顶层文件夹条目
    FileEntry top;
    top.name = topName + QStringLiteral("/");
    top.isDir = true;
    dosDateTime(folderInfo.lastModified(), &top.dosTime, &top.dosDate);
    entries.append(top);
    sourcePaths.append(QString());

    // 递归收集所有子项
    QDirIterator it(folderPath, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        QFileInfo fi = it.fileInfo();
        if (fi.isSymLink()) {
            continue; // 跳过符号链接，避免循环与越界
        }
        QString rel = fi.filePath();
        if (rel.startsWith(folderPath)) {
            rel = rel.mid(folderPath.length());
        }
        while (rel.startsWith(QLatin1Char('/')) || rel.startsWith(QLatin1Char('\\'))) {
            rel = rel.mid(1);
        }
        if (rel.isEmpty()) {
            continue;
        }
        rel = topName + QStringLiteral("/") + rel;
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));

        FileEntry e;
        e.name = rel;
        e.isDir = fi.isDir();
        if (e.isDir && !e.name.endsWith(QLatin1Char('/'))) {
            e.name += QLatin1Char('/');
        }
        dosDateTime(fi.lastModified(), &e.dosTime, &e.dosDate);
        entries.append(e);
        sourcePaths.append(e.isDir ? QString() : fi.absoluteFilePath());
    }

    if (entries.size() != sourcePaths.size() || entries.size() > 65535) {
        return false; // zip 格式单归档最多 65535 个条目
    }

    QSaveFile out(zipFilePath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    QByteArray central;
    for (int i = 0; i < entries.size(); ++i) {
        if (!writeEntry(out, entries[i], sourcePaths[i], &central)) {
            out.cancelWriting();
            return false;
        }
    }

    if (out.pos() > std::numeric_limits<quint32>::max()) return false;
    const quint32 centralOffset = static_cast<quint32>(out.pos());
    if (out.write(central) != central.size()) {
        out.cancelWriting();
        return false;
    }
    const quint32 centralSize = static_cast<quint32>(central.size());
    const quint16 entryCount = static_cast<quint16>(entries.size());

    QByteArray eocd;
    put32(eocd, SIG_END_OF_CENTRAL_DIR);
    put16(eocd, 0);              // disk number
    put16(eocd, 0);              // central dir start disk
    put16(eocd, entryCount);
    put16(eocd, entryCount);
    put32(eocd, centralSize);
    put32(eocd, centralOffset);
    put16(eocd, 0);              // comment length
    if (out.write(eocd) != eocd.size()) {
        out.cancelWriting();
        return false;
    }

    return out.commit();
}

bool extractFolderZip(const QString& zipFilePath, const QString& destination)
{
    QFile input(zipFilePath);
    if (!input.open(QIODevice::ReadOnly) || !QDir().mkpath(destination)) return false;
    const QDir root(destination);
    QSet<QString> paths;
    QVector<QByteArray> names;
    QVector<quint32> crcs, sizes;
    int count = 0;
    for (;;) {
        const QByteArray signature = input.read(4);
        if (signature.size() != 4) return false;
        const quint32 sig = qFromLittleEndian<quint32>(signature.constData());
        if (sig == SIG_CENTRAL_DIR_HEADER) {
            int entries = 0;
            quint32 current = sig;
            while (current == SIG_CENTRAL_DIR_HEADER) {
                const QByteArray c = input.read(42);
                if (c.size() != 42 || entries >= count) return false;
                const auto c16 = [&c](int n) { return qFromLittleEndian<quint16>(c.constData() + n); };
                const auto c32 = [&c](int n) { return qFromLittleEndian<quint32>(c.constData() + n); };
                const quint16 len = c16(24), extra = c16(26), comment = c16(28);
                const QByteArray name = input.read(len);
                if (name != names.at(entries) || c16(4) & 9 || c16(6) != METHOD_STORE
                    || c32(12) != crcs.at(entries) || c32(16) != sizes.at(entries)
                    || c32(20) != sizes.at(entries) || input.read(extra + comment).size() != extra + comment) return false;
                ++entries;
                const QByteArray next = input.read(4);
                if (next.size() != 4) return false;
                current = qFromLittleEndian<quint32>(next.constData());
            }
            if (current != SIG_END_OF_CENTRAL_DIR || entries != count || count == 0) return false;
            const QByteArray end = input.read(18);
            if (end.size() != 18) return false;
            const auto e16 = [&end](int n) { return qFromLittleEndian<quint16>(end.constData() + n); };
            return e16(0) == 0 && e16(2) == 0 && e16(4) == count && e16(6) == count
                && input.read(e16(16)).size() == e16(16);
        }
        if (sig != SIG_LOCAL_FILE_HEADER || ++count > 10000) return false;
        const QByteArray h = input.read(26);
        if (h.size() != 26) return false;
        const auto u16 = [&h](int offset) { return qFromLittleEndian<quint16>(h.constData() + offset); };
        const auto u32 = [&h](int offset) { return qFromLittleEndian<quint32>(h.constData() + offset); };
        const quint16 flags = u16(2), method = u16(4), nameSize = u16(22), extraSize = u16(24);
        const quint32 expectedCrc = u32(10), compressed = u32(14), size = u32(18);
        if ((flags & 9) || method != METHOD_STORE || compressed != size || !nameSize) return false;
        const QByteArray rawName = input.read(nameSize);
        if (rawName.size() != nameSize || input.read(extraSize).size() != extraSize) return false;
        names.append(rawName);
        crcs.append(expectedCrc);
        sizes.append(size);
        const QString name = QString::fromUtf8(rawName);
        if (name.toUtf8() != rawName || name.contains(QLatin1Char('\\')) || name.contains(QLatin1Char(':'))
            || name.startsWith(QLatin1Char('/')) || name.contains(QChar::Null)) return false;
        const QString clean = QDir::cleanPath(name);
        if (clean == QStringLiteral(".") || clean == QStringLiteral("..")
            || clean.startsWith(QStringLiteral("../")) || paths.contains(clean.toCaseFolded())) return false;
        paths.insert(clean.toCaseFolded());
        const QString path = root.filePath(clean);
        if (name.endsWith(QLatin1Char('/'))) {
            if (size || !QDir().mkpath(path)) return false;
            continue;
        }
        if (!QDir().mkpath(QFileInfo(path).path())) return false;
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly)) return false;
        quint32 crc = 0;
        quint64 remaining = size;
        while (remaining) {
            const QByteArray chunk = input.read(qMin<quint64>(remaining, CHUNK_SIZE));
            if (chunk.isEmpty() || output.write(chunk) != chunk.size()) return false;
            crc = updateCrc(crc, chunk.constData(), chunk.size());
            remaining -= chunk.size();
        }
        if (crc != expectedCrc || !output.commit()) return false;
    }
}

} // namespace qtox
