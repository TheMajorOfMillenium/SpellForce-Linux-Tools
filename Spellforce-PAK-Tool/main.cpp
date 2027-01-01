// The SpellForce MPF4 reader follows the Dragon UnPACKer source and is
// distributed under the Mozilla Public License 2.0. See LICENSE.

#include <QApplication>
#include <QAbstractButton>
#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSet>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <QtEndian>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace {

const QString AppName = QStringLiteral("SpellForce PAK Tool");
const QString AppVersion = QStringLiteral("0.4.0");
const QByteArray Mpf4Magic("MASSIVE PAKFILE V 4.0\r\n");

struct Entry {
    QString path;
    qint64 size = -1;
    QString modified;
    QString method;
    bool folder = false;
    bool link = false;
    qint64 offset = -1;
};

struct ListResult {
    bool ok = false;
    bool spellforce = false;
    QVector<Entry> entries;
    QString error;
};

struct OperationResult {
    bool ok = false;
    QString message;
};

struct PackItem {
    QString sourcePath;
    QString relativePath;
    qint32 size = 0;
    qint32 relativeOffset = 0;
    qint32 nameOffset = 0;
    qint32 directoryOffset = 0;
};

qint32 readLe32(const QByteArray &data, qsizetype offset)
{
    quint32 raw = 0;
    if (offset >= 0 && offset + 4 <= data.size())
        std::memcpy(&raw, data.constData() + offset, sizeof(raw));
    return static_cast<qint32>(qFromLittleEndian(raw));
}

QString find7z()
{
    for (const QString &candidate : {QStringLiteral("7z"), QStringLiteral("7zz"), QStringLiteral("7za")}) {
        const QString path = QStandardPaths::findExecutable(candidate);
        if (!path.isEmpty())
            return path;
    }
    return {};
}

bool run7z(const QStringList &arguments, QByteArray *standardOutput, QString *error)
{
    const QString executable = find7z();
    if (executable.isEmpty()) {
        *error = QStringLiteral("7-Zip was not found. Install a package that provides 7z, 7zz, or 7za.");
        return false;
    }
    QProcess process;
    process.start(executable, arguments);
    if (!process.waitForStarted(5000)) {
        *error = process.errorString();
        return false;
    }
    process.waitForFinished(-1);
    const QByteArray output = process.readAllStandardOutput();
    const QByteArray errors = process.readAllStandardError();
    if (standardOutput)
        *standardOutput = output;
    if (process.exitStatus() != QProcess::NormalExit || (process.exitCode() != 0 && process.exitCode() != 1)) {
        *error = QString::fromUtf8(errors.isEmpty() ? output : errors).trimmed();
        if (error->isEmpty())
            *error = QStringLiteral("7-Zip exited with status %1.").arg(process.exitCode());
        return false;
    }
    if (process.exitCode() == 1 && !errors.trimmed().isEmpty()) {
        *error = QString::fromUtf8(errors).trimmed();
        return false;
    }
    return true;
}

bool readReversedCString(QFile &source, qint64 offset, qint64 limit, QString *value, QString *error)
{
    if (offset < 0 || offset >= limit) {
        *error = QStringLiteral("A SpellForce PAK filename points outside its name table.");
        return false;
    }
    if (!source.seek(offset)) {
        *error = source.errorString();
        return false;
    }
    QByteArray raw;
    while (source.pos() < limit && raw.size() < 65536) {
        const QByteArray chunk = source.read(qMin<qint64>(256, limit - source.pos()));
        if (chunk.isEmpty())
            break;
        const qsizetype terminator = chunk.indexOf('\0');
        if (terminator >= 0) {
            raw.append(chunk.constData(), terminator);
            std::reverse(raw.begin(), raw.end());
            *value = QString::fromUtf8(raw);
            if (value->contains(QChar::ReplacementCharacter))
                *value = QString::fromLatin1(raw);
            return true;
        }
        raw += chunk;
    }
    *error = QStringLiteral("A SpellForce PAK filename is not terminated inside its name table.");
    return false;
}

ListResult listSpellforcePak(const QString &archivePath)
{
    ListResult result;
    QFile source(archivePath);
    if (!source.open(QIODevice::ReadOnly)) {
        result.error = source.errorString();
        return result;
    }
    const qint64 fileSize = source.size();
    if (fileSize < 92) {
        result.error = QStringLiteral("The SpellForce PAK header is truncated.");
        return result;
    }
    const QByteArray header = source.read(92);
    if (header.size() != 92 || readLe32(header, 0) != 4 || !header.mid(4, 24).startsWith(Mpf4Magic)) {
        result.error = QStringLiteral("This is not a supported SpellForce MPF4 PAK.");
        return result;
    }
    const qint32 count = readLe32(header, 76);
    const qint32 dataOffset = readLe32(header, 84);
    constexpr qint64 tableStart = 92;
    if (count < 0 || count > 10000000 || count > (fileSize - tableStart) / 16) {
        result.error = QStringLiteral("The SpellForce PAK has an invalid file count.");
        return result;
    }
    const qint64 nameStart = tableStart + static_cast<qint64>(count) * 16;
    if (nameStart > fileSize || dataOffset < nameStart || dataOffset > fileSize) {
        result.error = QStringLiteral("The SpellForce PAK contains invalid table offsets.");
        return result;
    }
    const QByteArray table = source.read(static_cast<qint64>(count) * 16);
    if (table.size() != static_cast<qint64>(count) * 16) {
        result.error = QStringLiteral("The SpellForce PAK file table is truncated.");
        return result;
    }
    result.entries.reserve(count);
    for (qint32 index = 0; index < count; ++index) {
        const qsizetype row = static_cast<qsizetype>(index) * 16;
        const qint32 size = readLe32(table, row);
        const qint32 relativeOffset = readLe32(table, row + 4);
        const quint32 nameOffset = static_cast<quint32>(readLe32(table, row + 8)) & 0xFFFFFFu;
        const quint32 directoryOffset = static_cast<quint32>(readLe32(table, row + 12)) & 0xFFFFFFu;
        QString filename;
        QString directory;
        if (!readReversedCString(source, nameStart + nameOffset + 2, dataOffset, &filename, &result.error)
            || !readReversedCString(source, nameStart + directoryOffset, dataOffset, &directory, &result.error))
            return result;
        QString member = directory.isEmpty() ? filename : directory + QLatin1Char('\\') + filename;
        member.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (member.startsWith(QLatin1Char('/')))
            member.remove(0, 1);
        while (member.endsWith(QLatin1Char('/')))
            member.chop(1);
        const qint64 absoluteOffset = static_cast<qint64>(dataOffset) + relativeOffset;
        if (size < 0 || relativeOffset < 0 || absoluteOffset > fileSize || size > fileSize - absoluteOffset) {
            result.error = QStringLiteral("The SpellForce PAK entry has an invalid data range: %1").arg(member);
            return result;
        }
        Entry entry;
        entry.path = member;
        entry.size = size;
        entry.method = QStringLiteral("MPF4");
        entry.offset = absoluteOffset;
        result.entries.append(entry);
    }
    result.ok = true;
    result.spellforce = true;
    return result;
}

ListResult listArchive(const QString &archivePath)
{
    ListResult result;
    QFileInfo info(archivePath);
    if (!info.isFile()) {
        result.error = QStringLiteral("Archive not found: %1").arg(archivePath);
        return result;
    }
    QFile source(archivePath);
    if (source.open(QIODevice::ReadOnly)) {
        const QByteArray signature = source.read(28);
        if (signature.size() == 28 && signature.mid(4, 24).startsWith(Mpf4Magic))
            return listSpellforcePak(archivePath);
    }

    QByteArray listing;
    if (!run7z({QStringLiteral("l"), QStringLiteral("-slt"), QStringLiteral("-ba"), QStringLiteral("--"), QFileInfo(archivePath).absoluteFilePath()}, &listing, &result.error))
        return result;
    const QString text = QString::fromUtf8(listing);
    const QStringList blocks = text.split(QRegularExpression(QStringLiteral("\\r?\\n\\s*\\r?\\n")), Qt::SkipEmptyParts);
    for (const QString &block : blocks) {
        QHash<QString, QString> values;
        const QStringList lines = block.split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const qsizetype separator = line.indexOf(QStringLiteral(" = "));
            if (separator >= 0)
                values.insert(line.left(separator), line.mid(separator + 3));
        }
        if (!values.contains(QStringLiteral("Path")))
            continue;
        Entry entry;
        entry.path = values.value(QStringLiteral("Path"));
        bool sizeOk = false;
        entry.size = values.value(QStringLiteral("Size")).toLongLong(&sizeOk);
        if (!sizeOk)
            entry.size = -1;
        entry.modified = values.value(QStringLiteral("Modified"));
        entry.method = values.value(QStringLiteral("Method"));
        entry.folder = values.value(QStringLiteral("Folder")) == QStringLiteral("+");
        entry.link = values.contains(QStringLiteral("Symbolic Link")) || values.contains(QStringLiteral("Hard Link"));
        result.entries.append(entry);
    }
    result.ok = true;
    return result;
}

bool isSafeMember(QString name)
{
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (name.endsWith(QLatin1Char('/')))
        name.chop(1);
    if (name.isEmpty())
        return false;
    if (name.startsWith(QLatin1Char('/')) || QRegularExpression(QStringLiteral("^[A-Za-z]:")).match(name).hasMatch())
        return false;
    const QStringList parts = name.split(QLatin1Char('/'));
    for (const QString &part : parts) {
        if (part == QStringLiteral("..") || part.isEmpty())
            return false;
    }
    return true;
}

OperationResult extractArchive(const QString &archivePath, const QString &destination,
                               const QVector<Entry> &entries, const QStringList &selected)
{
    OperationResult result;
    if (selected.isEmpty()) {
        result.message = QStringLiteral("There are no archive entries to extract.");
        return result;
    }
    QHash<QString, Entry> byPath;
    for (const Entry &entry : entries)
        byPath.insert(entry.path, entry);
    for (const QString &member : selected) {
        if (!byPath.contains(member)) {
            result.message = QStringLiteral("The selected path is not present in the archive: %1").arg(member);
            return result;
        }
        if (!isSafeMember(member)) {
            result.message = QStringLiteral("Extraction stopped because the archive contains an unsafe path: %1").arg(member);
            return result;
        }
        if (byPath.value(member).link) {
            result.message = QStringLiteral("Extraction of symbolic or hard links is disabled for safety: %1").arg(member);
            return result;
        }
    }
    if (!QDir().mkpath(destination)) {
        result.message = QStringLiteral("Could not create destination folder: %1").arg(destination);
        return result;
    }

    const bool spellforce = !entries.isEmpty() && entries.first().offset >= 0;
    if (spellforce) {
        QFile source(archivePath);
        if (!source.open(QIODevice::ReadOnly)) {
            result.message = source.errorString();
            return result;
        }
        const QString root = QFileInfo(destination).canonicalFilePath();
        if (root.isEmpty()) {
            result.message = QStringLiteral("Could not resolve destination folder: %1").arg(destination);
            return result;
        }
        for (const QString &member : selected) {
            const Entry entry = byPath.value(member);
            const QString normalized = member;
            const QString target = QDir(root).filePath(normalized);
            const QString parent = QFileInfo(target).absolutePath();
            if (!QDir().mkpath(parent)) {
                result.message = QStringLiteral("Could not create folder for: %1").arg(member);
                return result;
            }
            const QString canonicalParent = QFileInfo(parent).canonicalFilePath();
            if (canonicalParent != root && !canonicalParent.startsWith(root + QDir::separator())) {
                result.message = QStringLiteral("Extraction stopped because a destination path escapes the selected folder: %1").arg(member);
                return result;
            }
            const QFileInfo targetInfo(target);
            if (targetInfo.exists() || targetInfo.isSymLink())
                continue;
            QFile output(target);
            if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                if (QFileInfo(target).exists())
                    continue;
                result.message = QStringLiteral("Could not write %1: %2").arg(member, output.errorString());
                return result;
            }
            if (!source.seek(entry.offset)) {
                output.close();
                QFile::remove(target);
                result.message = QStringLiteral("Could not seek to archive entry: %1").arg(member);
                return result;
            }
            qint64 remaining = entry.size;
            while (remaining > 0) {
                const QByteArray bytes = source.read(qMin<qint64>(1024 * 1024, remaining));
                if (bytes.isEmpty() || output.write(bytes) != bytes.size()) {
                    output.close();
                    QFile::remove(target);
                    result.message = QStringLiteral("The SpellForce PAK entry is truncated or could not be written: %1").arg(member);
                    return result;
                }
                remaining -= bytes.size();
            }
        }
        result.ok = true;
        result.message = destination;
        return result;
    }

    QStringList arguments{QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-aos"),
                          QStringLiteral("-o") + QFileInfo(destination).absoluteFilePath(),
                          QStringLiteral("-bso0"), QStringLiteral("-bsp0"), QStringLiteral("--"),
                          QFileInfo(archivePath).absoluteFilePath()};
    QSet<QString> selectedSet;
    for (const QString &member : selected)
        selectedSet.insert(member);
    QSet<QString> allSet;
    for (const Entry &entry : entries)
        allSet.insert(entry.path);
    if (selectedSet != allSet)
        arguments.append(selected);
    QString error;
    if (!run7z(arguments, nullptr, &error)) {
        result.message = error;
        return result;
    }
    result.ok = true;
    result.message = destination;
    return result;
}

void writeLe32(QByteArray &data, qsizetype offset, quint32 value)
{
    qToLittleEndian<quint32>(value, reinterpret_cast<uchar *>(data.data() + offset));
}

QByteArray reversedUtf8(QString value)
{
    QByteArray bytes = value.toUtf8();
    std::reverse(bytes.begin(), bytes.end());
    return bytes;
}

quint16 mpf4NameHash(QString relativePath)
{
    QByteArray bytes = relativePath.replace(QLatin1Char('/'), QLatin1Char('\\')).toUtf8().toLower();
    quint16 hash = 0;
    for (const char byte : bytes)
        hash = static_cast<quint16>(hash * 31 + static_cast<qint8>(byte));
    return hash;
}

QByteArray makeAssetScript(const QString &root)
{
    struct Section {
        QString title;
        QString variable;
        QString directory;
        QStringList extensions;
    };
    const QVector<Section> sections{
        {QStringLiteral("Animations included with this mod"), QStringLiteral("Anims"), QStringLiteral("animation"), {QStringLiteral("bob")}},
        {QStringLiteral("Skeletons included with this mod"), QStringLiteral("Bones"), QStringLiteral("animation"), {QStringLiteral("bor")}},
        {QStringLiteral("Meshes included with this mod"), QStringLiteral("Meshes"), QStringLiteral("mesh"), {QStringLiteral("msb"), QStringLiteral("msh")}},
        {QStringLiteral("Battle sounds included with this mod"), QStringLiteral("BattleSounds"), QStringLiteral("sound/speech/battle"), {QStringLiteral("wav")}},
    };
    QByteArray script;
    QTextStream output(&script, QIODevice::WriteOnly);
    const QDateTime now = QDateTime::currentDateTime();
    output << "-- Created by tool_filepacker.exe on " << now.toString(QStringLiteral("hh:mm, dd.MM.yyyy")) << "\r\n";
    output << "return\r\n{\r\n";
    for (const Section &section : sections) {
        output << "-- " << section.title << "\r\n";
        output << section.variable << " = {\r\n";
        const QDir directory(QDir(root).filePath(section.directory));
        if (directory.exists()) {
            QStringList names;
            for (const QFileInfo &info : directory.entryInfoList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
                if (section.extensions.contains(info.suffix(), Qt::CaseInsensitive))
                    names.append(info.fileName());
            }
            for (const QString &name : names) {
                QString escaped = name;
                escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
                escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
                output << "\"" << escaped << "\",\r\n";
            }
        }
        output << "},\r\n";
    }
    output << "}\r\n";
    output.flush();
    return script;
}

OperationResult packFolder(const QString &folderPath, bool createAssetScript)
{
    OperationResult result;
    const QString root = QFileInfo(folderPath).canonicalFilePath();
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        result.message = QStringLiteral("Folder not found: %1").arg(folderPath);
        return result;
    }

    QVector<PackItem> items;
    QDirIterator iterator(root, QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                          QDirIterator::Subdirectories);
    const QDir rootDir(root);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        const QFileInfo info = iterator.fileInfo();
        if (!info.isFile() || info.isSymLink())
            continue;
        const QString relative = rootDir.relativeFilePath(path);
        if (relative == QStringLiteral("assets.lua"))
            continue;
        if (info.size() > std::numeric_limits<qint32>::max()) {
            result.message = QStringLiteral("File is too large for the MPF4 format: %1").arg(relative);
            return result;
        }
        PackItem item;
        item.sourcePath = path;
        item.relativePath = relative;
        item.size = static_cast<qint32>(info.size());
        items.append(item);
    }
    if (items.isEmpty()) {
        result.message = QStringLiteral("There are no files to pack. Empty PAK files are not allowed.");
        return result;
    }
    std::sort(items.begin(), items.end(), [](const PackItem &left, const PackItem &right) {
        return QString::compare(left.relativePath, right.relativePath, Qt::CaseInsensitive) < 0;
    });
    if (items.size() > std::numeric_limits<qint32>::max()) {
        result.message = QStringLiteral("Too many files for the MPF4 format.");
        return result;
    }

    QByteArray names;
    qint64 totalDataSize = 0;
    for (PackItem &item : items) {
        if (names.size() > 0xFFFFFF) {
            result.message = QStringLiteral("The MPF4 filename table exceeds its 24-bit offset limit.");
            return result;
        }
        item.nameOffset = names.size();
        const QString relative = item.relativePath;
        const quint16 hash = mpf4NameHash(relative);
        names.append(static_cast<char>((hash >> 8) & 0xFF));
        names.append(static_cast<char>(hash & 0xFF));
        const qsizetype slash = relative.lastIndexOf(QLatin1Char('/'));
        const QString filename = slash < 0 ? relative : relative.mid(slash + 1);
        const QString directory = slash < 0 ? QString() : relative.left(slash).replace(QLatin1Char('/'), QLatin1Char('\\'));
        names += reversedUtf8(filename);
        names.append('\0');
        if (names.size() > 0xFFFFFF) {
            result.message = QStringLiteral("The MPF4 filename table exceeds its 24-bit offset limit.");
            return result;
        }
        item.directoryOffset = names.size();
        names += reversedUtf8(directory);
        names.append('\0');
        if (totalDataSize > std::numeric_limits<qint32>::max() - item.size) {
            result.message = QStringLiteral("The MPF4 archive exceeds its 2 GiB size limit.");
            return result;
        }
        item.relativeOffset = static_cast<qint32>(totalDataSize);
        totalDataSize += item.size;
    }
    const qint64 dataOffset = 92 + static_cast<qint64>(items.size()) * 16 + names.size();
    const qint64 archiveSize = dataOffset + totalDataSize;
    const qint64 paddedSize = (archiveSize + 4095) & ~qint64(4095);
    if (dataOffset > std::numeric_limits<qint32>::max() || paddedSize > std::numeric_limits<qint32>::max()) {
        result.message = QStringLiteral("The MPF4 archive exceeds its 2 GiB size limit.");
        return result;
    }

    const QString outputPath = QFileInfo(root).absolutePath() + QLatin1Char('/') + QFileInfo(root).fileName() + QStringLiteral(".pak");
    QByteArray header(92, '\0');
    writeLe32(header, 0, 4);
    const QByteArray id("MASSIVE PAKFILE V 4.0\r\n");
    std::memcpy(header.data() + 4, id.constData(), qMin<qsizetype>(24, id.size()));
    writeLe32(header, 72, 0);
    writeLe32(header, 76, static_cast<quint32>(items.size()));
    writeLe32(header, 80, 0);
    writeLe32(header, 84, static_cast<quint32>(dataOffset));
    writeLe32(header, 88, static_cast<quint32>(paddedSize));

    QByteArray table(items.size() * 16, '\0');
    for (qsizetype index = 0; index < items.size(); ++index) {
        const PackItem &item = items.at(index);
        const qsizetype row = index * 16;
        writeLe32(table, row, static_cast<quint32>(item.size));
        writeLe32(table, row + 4, static_cast<quint32>(item.relativeOffset));
        writeLe32(table, row + 8, static_cast<quint32>(item.nameOffset));
        writeLe32(table, row + 12, static_cast<quint32>(item.directoryOffset));
    }

    QSaveFile output(outputPath);
    if (!output.open(QIODevice::WriteOnly)) {
        result.message = QStringLiteral("Can't create the output file '%1': %2").arg(outputPath, output.errorString());
        return result;
    }
    auto writeBytes = [&output](const QByteArray &bytes) {
        return output.write(bytes) == bytes.size();
    };
    if (!writeBytes(header) || !writeBytes(table) || !writeBytes(names)) {
        result.message = QStringLiteral("Error while writing the PAK header.");
        output.cancelWriting();
        return result;
    }
    QByteArray buffer(1024 * 1024, Qt::Uninitialized);
    for (const PackItem &item : items) {
        QFile input(item.sourcePath);
        if (!input.open(QIODevice::ReadOnly)) {
            result.message = QStringLiteral("Can't read input file '%1': %2").arg(item.relativePath, input.errorString());
            output.cancelWriting();
            return result;
        }
        qint64 remaining = item.size;
        while (remaining > 0) {
            const qint64 request = qMin<qint64>(buffer.size(), remaining);
            const QByteArray bytes = input.read(request);
            if (bytes.size() != request || output.write(bytes) != bytes.size()) {
                result.message = QStringLiteral("Error while reading or writing file: %1").arg(item.relativePath);
                output.cancelWriting();
                return result;
            }
            remaining -= bytes.size();
        }
        if (!input.atEnd()) {
            result.message = QStringLiteral("Input file changed size during packing: %1").arg(item.relativePath);
            output.cancelWriting();
            return result;
        }
    }
    const qint64 paddingSize = paddedSize - archiveSize;
    if (paddingSize > 0) {
        const QByteArray padding(static_cast<qsizetype>(paddingSize), '\0');
        if (!writeBytes(padding)) {
            result.message = QStringLiteral("Could not pad the PAK file to its 4 KiB boundary.");
            output.cancelWriting();
            return result;
        }
    }
    if (!output.commit()) {
        result.message = QStringLiteral("Could not finish the PAK file: %1").arg(output.errorString());
        return result;
    }

    QString message = QStringLiteral("Created %1").arg(outputPath);
    if (createAssetScript) {
        const QString scriptPath = QDir(root).filePath(QStringLiteral("assets.lua"));
        QSaveFile script(scriptPath);
        const QByteArray scriptBytes = makeAssetScript(root);
        if (!script.open(QIODevice::WriteOnly) || script.write(scriptBytes) != scriptBytes.size() || !script.commit()) {
            result.message = QStringLiteral("Created %1, but could not write %2: %3")
                                 .arg(outputPath, scriptPath, script.errorString());
            return result;
        }
        message += QStringLiteral("\nCreated %1").arg(scriptPath);
    }
    result.ok = true;
    result.message = message;
    return result;
}

QString displaySize(qint64 size, bool folder)
{
    if (folder)
        return QStringLiteral("—");
    if (size < 0)
        return QStringLiteral("Unknown");
    const QStringList units{QStringLiteral("B"), QStringLiteral("KB"), QStringLiteral("MB"), QStringLiteral("GB"), QStringLiteral("TB")};
    double value = static_cast<double>(size);
    int unit = 0;
    while (value >= 1024.0 && unit < units.size() - 1) {
        value /= 1024.0;
        ++unit;
    }
    return unit == 0 ? QStringLiteral("%1 B").arg(size) : QStringLiteral("%1 %2").arg(value, 0, 'f', 1).arg(units.at(unit));
}

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(QString initialArchive = {})
        : m_initialArchive(std::move(initialArchive))
    {
        setWindowTitle(AppName);
        setWindowIcon(QIcon(QStringLiteral(":/icons/spellforce-pak-tool.png")));
        resize(980, 640);
        createActions();
        createUi();
        updateActions();
        if (!m_initialArchive.isEmpty())
            QTimer::singleShot(0, this, [this] { loadArchive(m_initialArchive); });
    }

private:
    void createActions()
    {
        m_openAction = new QAction(QIcon::fromTheme(QStringLiteral("document-open")), QStringLiteral("Open archive…"), this);
        m_openAction->setShortcut(QKeySequence::Open);
        connect(m_openAction, &QAction::triggered, this, [this] { chooseArchive(); });
        m_closeAction = new QAction(QStringLiteral("Close archive"), this);
        connect(m_closeAction, &QAction::triggered, this, [this] { closeArchive(); });
        m_quitAction = new QAction(QStringLiteral("Quit"), this);
        m_quitAction->setShortcut(QKeySequence::Quit);
        connect(m_quitAction, &QAction::triggered, this, &QWidget::close);
        m_allAction = new QAction(QIcon::fromTheme(QStringLiteral("archive-extract")), QStringLiteral("Extract all…"), this);
        connect(m_allAction, &QAction::triggered, this, [this] { chooseDestination({}); });
        m_selectedAction = new QAction(QIcon::fromTheme(QStringLiteral("document-save")), QStringLiteral("Extract selected…"), this);
        m_selectedAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+E")));
        connect(m_selectedAction, &QAction::triggered, this, [this] { extractSelected(); });
        m_openSelectedAction = new QAction(QIcon::fromTheme(QStringLiteral("document-open")), QStringLiteral("Open selected with desktop app"), this);
        connect(m_openSelectedAction, &QAction::triggered, this, [this] { openSelected(); });
        m_packAction = new QAction(QIcon::fromTheme(QStringLiteral("package-x-generic")), QStringLiteral("Pack folder…"), this);
        connect(m_packAction, &QAction::triggered, this, [this] { choosePackFolder(); });
    }

    void createUi()
    {
        QMenu *fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
        fileMenu->addAction(m_openAction);
        fileMenu->addAction(m_closeAction);
        fileMenu->addSeparator();
        fileMenu->addAction(m_quitAction);
        QMenu *archiveMenu = menuBar()->addMenu(QStringLiteral("&Archive"));
        archiveMenu->addAction(m_packAction);
        archiveMenu->addSeparator();
        archiveMenu->addAction(m_allAction);
        archiveMenu->addAction(m_selectedAction);
        archiveMenu->addAction(m_openSelectedAction);

        QToolBar *toolbar = addToolBar(QStringLiteral("Archive"));
        toolbar->setMovable(false);
        toolbar->addAction(m_openAction);
        toolbar->addAction(m_packAction);
        toolbar->addAction(m_allAction);
        toolbar->addAction(m_selectedAction);
        toolbar->addAction(m_openSelectedAction);

        QWidget *central = new QWidget(this);
        QVBoxLayout *layout = new QVBoxLayout(central);
        layout->setContentsMargins(8, 8, 8, 8);
        QHBoxLayout *searchLayout = new QHBoxLayout;
        searchLayout->addWidget(new QLabel(QStringLiteral("Filter"), central));
        m_search = new QLineEdit(central);
        m_search->setPlaceholderText(QStringLiteral("Type part of a path or filename"));
        searchLayout->addWidget(m_search, 1);
        m_countLabel = new QLabel(central);
        searchLayout->addWidget(m_countLabel);
        layout->addLayout(searchLayout);

        m_table = new QTableWidget(central);
        m_table->setColumnCount(4);
        m_table->setHorizontalHeaderLabels({QStringLiteral("Path"), QStringLiteral("Size"),
                                            QStringLiteral("Modified"), QStringLiteral("Method")});
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_table->setSortingEnabled(true);
        m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        layout->addWidget(m_table, 1);
        setCentralWidget(central);
        m_status = new QLabel(QStringLiteral("Open an archive to browse its contents."), this);
        statusBar()->addWidget(m_status, 1);

        connect(m_search, &QLineEdit::textChanged, this, [this] { refreshRows(); });
        connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateActions(); });
        connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
            if (QTableWidgetItem *item = m_table->item(row, 0))
                openMember(item->data(Qt::UserRole).toString());
        });
    }

    QStringList selectedPaths() const
    {
        QStringList paths;
        const QModelIndexList rows = m_table->selectionModel()->selectedRows(0);
        for (const QModelIndex &index : rows) {
            const QTableWidgetItem *item = m_table->item(index.row(), 0);
            if (item)
                paths.append(item->data(Qt::UserRole).toString());
        }
        return paths;
    }

    void updateActions()
    {
        const bool hasArchive = !m_archive.isEmpty();
        const bool idle = !m_busy;
        const QStringList selected = selectedPaths();
        m_closeAction->setEnabled(hasArchive && idle);
        m_allAction->setEnabled(hasArchive && idle);
        m_selectedAction->setEnabled(hasArchive && idle && !selected.isEmpty());
        m_openSelectedAction->setEnabled(hasArchive && idle && selected.size() == 1);
        m_openAction->setEnabled(idle);
        m_packAction->setEnabled(idle);
    }

    void chooseArchive()
    {
        const QString startDirectory = m_archive.isEmpty() ? QString() : QFileInfo(m_archive).absolutePath();
        const QString filename = QFileDialog::getOpenFileName(this, QStringLiteral("Open archive"), startDirectory);
        if (!filename.isEmpty())
            loadArchive(filename);
    }

    void loadArchive(const QString &filename)
    {
        m_status->setText(QStringLiteral("Reading archive index…"));
        QApplication::processEvents();
        const ListResult result = listArchive(filename);
        if (!result.ok) {
            m_status->setText(QStringLiteral("Could not read the archive."));
            QMessageBox::critical(this, AppName, result.error);
            return;
        }
        m_archive = QFileInfo(filename).absoluteFilePath();
        m_entries = result.entries;
        m_spellforce = result.spellforce;
        setWindowTitle(QStringLiteral("%1 — %2").arg(AppName, QFileInfo(m_archive).fileName()));
        m_search->clear();
        refreshRows();
        m_status->setText(QStringLiteral("Opened %1%2")
                              .arg(m_archive, m_spellforce ? QStringLiteral(" (SpellForce MPF4)") : QString()));
        updateActions();
    }

    void closeArchive()
    {
        m_archive.clear();
        m_entries.clear();
        m_spellforce = false;
        m_table->setRowCount(0);
        m_countLabel->clear();
        setWindowTitle(AppName);
        m_status->setText(QStringLiteral("Open an archive to browse its contents."));
        updateActions();
    }

    void refreshRows()
    {
        const QString query = m_search->text().trimmed();
        m_table->setSortingEnabled(false);
        m_table->setRowCount(0);
        int visible = 0;
        for (const Entry &entry : m_entries) {
            if (!query.isEmpty() && !entry.path.contains(query, Qt::CaseInsensitive))
                continue;
            const int row = m_table->rowCount();
            m_table->insertRow(row);
            auto *path = new QTableWidgetItem(entry.path);
            path->setData(Qt::UserRole, entry.path);
            m_table->setItem(row, 0, path);
            m_table->setItem(row, 1, new QTableWidgetItem(displaySize(entry.size, entry.folder)));
            m_table->setItem(row, 2, new QTableWidgetItem(entry.modified));
            m_table->setItem(row, 3, new QTableWidgetItem(entry.method));
            ++visible;
        }
        m_table->setSortingEnabled(true);
        m_countLabel->setText(QStringLiteral("%1 of %2 entries").arg(visible).arg(m_entries.size()));
        updateActions();
    }

    void chooseDestination(QStringList selected)
    {
        if (m_archive.isEmpty())
            return;
        const QString defaultDirectory = QFileInfo(m_archive).absolutePath();
        const QString destination = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose extraction folder"), defaultDirectory);
        if (!destination.isEmpty())
            startExtraction(destination, std::move(selected));
    }

    void choosePackFolder()
    {
        const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("Choose mod folder to pack"));
        if (folder.isEmpty())
            return;
        const QString outputPath = QFileInfo(folder).absolutePath() + QLatin1Char('/') + QFileInfo(folder).fileName() + QStringLiteral(".pak");
        if (QFileInfo::exists(outputPath)) {
            const auto response = QMessageBox::question(this, AppName,
                QStringLiteral("Replace the existing PAK?\n\n%1").arg(outputPath),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (response != QMessageBox::Yes)
                return;
        }
        QMessageBox dialog(QMessageBox::Question, QStringLiteral("Create asset script?"),
                           QStringLiteral("The original Filepacker creates assets.lua with the PAK. Create it too?"),
                           QMessageBox::NoButton, this);
        QAbstractButton *withScript = dialog.addButton(QStringLiteral("PAK + assets.lua"), QMessageBox::AcceptRole);
        QAbstractButton *pakOnly = dialog.addButton(QStringLiteral("PAK only"), QMessageBox::ActionRole);
        dialog.addButton(QMessageBox::Cancel);
        dialog.exec();
        if (dialog.clickedButton() == withScript)
            startPacking(folder, true);
        else if (dialog.clickedButton() == pakOnly)
            startPacking(folder, false);
    }

    void startPacking(const QString &folder, bool createAssetScript)
    {
        if (m_busy)
            return;
        m_busy = true;
        m_status->setText(QStringLiteral("Packing mod folder…"));
        updateActions();
        auto *watcher = new QFutureWatcher<OperationResult>(this);
        connect(watcher, &QFutureWatcher<OperationResult>::finished, this, [this, watcher] {
            const OperationResult result = watcher->result();
            watcher->deleteLater();
            m_busy = false;
            updateActions();
            if (result.ok) {
                m_status->setText(QStringLiteral("Folder packed."));
                QMessageBox::information(this, AppName, result.message);
            } else {
                m_status->setText(QStringLiteral("Packing failed."));
                QMessageBox::critical(this, AppName, result.message);
            }
        });
        watcher->setFuture(QtConcurrent::run([folder, createAssetScript] {
            return packFolder(folder, createAssetScript);
        }));
    }

    void extractSelected()
    {
        const QStringList selected = selectedPaths();
        if (selected.isEmpty()) {
            QMessageBox::information(this, AppName, QStringLiteral("Select one or more archive entries first."));
            return;
        }
        chooseDestination(selected);
    }

    void startExtraction(const QString &destination, QStringList selected)
    {
        if (m_busy || m_archive.isEmpty())
            return;
        if (selected.isEmpty()) {
            for (const Entry &entry : m_entries)
                selected.append(entry.path);
        }
        const QString archive = m_archive;
        const QVector<Entry> entries = m_entries;
        m_busy = true;
        m_status->setText(QStringLiteral("Extracting… existing files will be skipped."));
        updateActions();
        auto *watcher = new QFutureWatcher<OperationResult>(this);
        connect(watcher, &QFutureWatcher<OperationResult>::finished, this, [this, watcher] {
            const OperationResult result = watcher->result();
            watcher->deleteLater();
            m_busy = false;
            updateActions();
            if (result.ok) {
                m_status->setText(QStringLiteral("Extracted to %1").arg(result.message));
                QMessageBox::information(this, AppName, QStringLiteral("Extraction finished.\n\nDestination: %1").arg(result.message));
            } else {
                m_status->setText(QStringLiteral("Extraction failed."));
                QMessageBox::critical(this, AppName, result.message);
            }
        });
        watcher->setFuture(QtConcurrent::run([archive, destination, entries, selected] {
            return extractArchive(archive, destination, entries, selected);
        }));
    }

    void openSelected()
    {
        const QStringList selected = selectedPaths();
        if (selected.size() != 1) {
            QMessageBox::information(this, AppName, QStringLiteral("Select one file to open with its desktop app."));
            return;
        }
        openMember(selected.first());
    }

    void openMember(const QString &member)
    {
        if (m_archive.isEmpty())
            return;
        const auto iterator = std::find_if(m_entries.cbegin(), m_entries.cend(), [&member](const Entry &entry) {
            return entry.path == member;
        });
        if (iterator == m_entries.cend())
            return;
        if (iterator->folder) {
            m_search->setText(member);
            return;
        }
        if (!isSafeMember(member)) {
            QMessageBox::critical(this, AppName, QStringLiteral("This path cannot be opened because it is not safe to extract."));
            return;
        }
        const QByteArray digest = QCryptographicHash::hash(m_archive.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
        QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (cacheRoot.isEmpty())
            cacheRoot = QDir::homePath() + QStringLiteral("/.cache/spellforce-pak-tool");
        const QString cache = cacheRoot + QStringLiteral("/opened/") + QString::fromLatin1(digest);
        const QString target = QDir(cache).filePath(member);
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile::remove(target);
        const OperationResult result = extractArchive(m_archive, cache, m_entries, {member});
        if (!result.ok) {
            QMessageBox::critical(this, AppName, result.message);
            return;
        }
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target)))
            QMessageBox::critical(this, AppName, QStringLiteral("No desktop application could open %1.").arg(member));
        else
            m_status->setText(QStringLiteral("Opened %1 with the desktop app").arg(member));
    }

    QString m_initialArchive;
    QString m_archive;
    QVector<Entry> m_entries;
    bool m_spellforce = false;
    bool m_busy = false;
    QAction *m_openAction = nullptr;
    QAction *m_closeAction = nullptr;
    QAction *m_quitAction = nullptr;
    QAction *m_allAction = nullptr;
    QAction *m_selectedAction = nullptr;
    QAction *m_openSelectedAction = nullptr;
    QAction *m_packAction = nullptr;
    QLineEdit *m_search = nullptr;
    QLabel *m_countLabel = nullptr;
    QLabel *m_status = nullptr;
    QTableWidget *m_table = nullptr;
};

} // namespace

int main(int argc, char *argv[])
{
    char notableAlias[] = "--notable";
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "-notable")
            argv[i] = notableAlias;
    }
    bool terminalMode = false;
    for (int i = 1; i < argc; ++i) {
        const QByteArray argument(argv[i]);
        if (argument == "--list" || argument == "--extract-to" || argument == "--pack" || argument == "--notable"
            || argument == "--help" || argument == "-h" || argument == "--version") {
            terminalMode = true;
            break;
        }
        if (!argument.startsWith('-') && QFileInfo(QString::fromLocal8Bit(argv[i])).isDir()) {
            terminalMode = true;
            break;
        }
    }
    if (terminalMode)
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(AppName);
    QCoreApplication::setApplicationVersion(AppVersion);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Browse, pack, and unpack SpellForce archives on Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption listOption(QStringLiteral("list"), QStringLiteral("List archive entries in the terminal."));
    const QCommandLineOption extractOption(QStringLiteral("extract-to"), QStringLiteral("Extract the archive to DIR."), QStringLiteral("DIR"));
    const QCommandLineOption packOption(QStringLiteral("pack"), QStringLiteral("Pack a mod folder into a SpellForce MPF4 PAK."), QStringLiteral("DIR"));
    const QCommandLineOption notableOption(QStringLiteral("notable"), QStringLiteral("Do not create assets.lua when packing."));
    parser.addOption(listOption);
    parser.addOption(extractOption);
    parser.addOption(packOption);
    parser.addOption(notableOption);
    parser.addPositionalArgument(QStringLiteral("archive-or-folder"), QStringLiteral("Archive to open or mod folder to pack."));
    parser.addPositionalArgument(QStringLiteral("members"), QStringLiteral("Optional exact archive paths for extraction."), QStringLiteral("[member…]"));
    parser.process(app);
    const QStringList positional = parser.positionalArguments();
    if (parser.isSet(packOption) || (!positional.isEmpty() && QFileInfo(positional.first()).isDir())) {
        if (parser.isSet(listOption) || parser.isSet(extractOption)) {
            QTextStream(stderr) << "--pack cannot be combined with --list or --extract-to.\n";
            return 2;
        }
        if (parser.isSet(packOption) && !positional.isEmpty()) {
            QTextStream(stderr) << "Pass the folder with either --pack DIR or as the first positional argument.\n";
            return 2;
        }
        const QString folder = parser.isSet(packOption) ? parser.value(packOption) : positional.first();
        const OperationResult packed = packFolder(folder, !parser.isSet(notableOption));
        if (!packed.ok) {
            QTextStream(stderr) << AppName << ": " << packed.message << '\n';
            return 2;
        }
        QTextStream(stdout) << packed.message << '\n';
        return 0;
    }
    if (parser.isSet(listOption) || parser.isSet(extractOption)) {
        if (positional.isEmpty()) {
            QTextStream(stderr) << "An archive path is required for --list and --extract-to.\n";
            return 2;
        }
        const ListResult result = listArchive(positional.first());
        if (!result.ok) {
            QTextStream(stderr) << AppName << ": " << result.error << '\n';
            return 2;
        }
        if (parser.isSet(listOption)) {
            QTextStream output(stdout);
            for (const Entry &entry : result.entries) {
                output << (entry.folder ? "DIR " : "FILE") << ' '
                       << displaySize(entry.size, entry.folder).rightJustified(10) << "  " << entry.path << '\n';
            }
            return 0;
        }
        QStringList selected = positional.mid(1);
        if (selected.isEmpty()) {
            for (const Entry &entry : result.entries)
                selected.append(entry.path);
        }
        const OperationResult operation = extractArchive(positional.first(), parser.value(extractOption), result.entries, selected);
        if (!operation.ok) {
            QTextStream(stderr) << AppName << ": " << operation.message << '\n';
            return 2;
        }
        QTextStream(stdout) << "Extracted to " << operation.message << '\n';
        return 0;
    }
    if (positional.size() > 1) {
        QTextStream(stderr) << "Archive members can only be used with --extract-to.\n";
        return 2;
    }
    MainWindow window(positional.isEmpty() ? QString() : positional.first());
    window.show();
    return app.exec();
}
