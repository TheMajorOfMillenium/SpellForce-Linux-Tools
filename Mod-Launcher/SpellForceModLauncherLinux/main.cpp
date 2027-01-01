#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QMainWindow>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {

const QString GameFolderName = QStringLiteral("Spellforce Platinum Edition");
const QString GameExecutable = QStringLiteral("SpellForce.exe");
const QString SteamAppId = QStringLiteral("39540");

struct ModInfo {
    QString rootPath;
    QString name;
    QString source;
    QString assetsPath;
    QString dataPath;
    QString assetsMd5;
    QString dataMd5;
    qint64 assetsSize = 0;
    qint64 dataSize = 0;
};

struct ScanResult {
    QVector<ModInfo> mods;
    QStringList warnings;
    QString error;
};

QString canonicalOrAbsolute(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}

QStringList steamRoots()
{
    const QString home = QDir::homePath();
    QStringList roots{
        home + QStringLiteral("/.local/share/Steam"),
        home + QStringLiteral("/.steam/steam"),
        home + QStringLiteral("/.steam/root"),
        home + QStringLiteral("/Steam")
    };
    const QStringList initial = roots;
    const QRegularExpression pathRegex(QStringLiteral("\\\"path\\\"\\s*\\\"([^\\\"]+)\\\""));
    for (const QString &root : initial) {
        QFile libraryFile(QDir(root).filePath(QStringLiteral("steamapps/libraryfolders.vdf")));
        if (!libraryFile.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QString content = QString::fromUtf8(libraryFile.readAll());
        auto match = pathRegex.globalMatch(content);
        while (match.hasNext())
            roots.append(match.next().captured(1));
    }

    QStringList unique;
    for (const QString &root : roots) {
        const QString canonical = canonicalOrAbsolute(root);
        if (QFileInfo(canonical).isDir() && !unique.contains(canonical))
            unique.append(canonical);
    }
    return unique;
}

QStringList gameDirectoryCandidates()
{
    QStringList result;
    for (const QString &root : steamRoots()) {
        result.append(QDir(root).filePath(QStringLiteral("steamapps/common/") + GameFolderName));
    }
    return result;
}

QString findGameDirectory()
{
    for (const QString &candidate : gameDirectoryCandidates()) {
        if (QFileInfo(QDir(candidate).filePath(GameExecutable)).isFile())
            return canonicalOrAbsolute(candidate);
    }
    return {};
}

QString steamAppsForGame(const QString &gamePath)
{
    QDir current(canonicalOrAbsolute(gamePath));
    while (!current.isRoot()) {
        if (current.dirName().compare(QStringLiteral("steamapps"), Qt::CaseInsensitive) == 0)
            return current.absolutePath();
        if (!current.cdUp())
            break;
    }
    return {};
}

QString windowsPathForProton(const QString &path)
{
    QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    clean.replace(QLatin1Char('/'), QLatin1Char('\\'));
    if (QFileInfo(path).isAbsolute() && path.startsWith(QLatin1Char('/')))
        return QStringLiteral("Z:") + clean;
    return clean;
}

bool fileMd5(const QString &path, QString *digest, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Could not read %1: %2").arg(path, file.errorString());
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Md5);
    while (!file.atEnd()) {
        const QByteArray bytes = file.read(4 * 1024 * 1024);
        if (bytes.isEmpty() && file.error() != QFileDevice::NoError) {
            if (error)
                *error = QStringLiteral("Could not hash %1: %2").arg(path, file.errorString());
            return false;
        }
        hash.addData(bytes);
    }
    *digest = QString::fromLatin1(hash.result().toHex());
    return true;
}

bool onlyScriptAssetsLua(const QString &scriptPath)
{
    const QFileInfo directoryInfo(scriptPath);
    if (!directoryInfo.isDir() || directoryInfo.isSymLink())
        return false;
    QDir directory(scriptPath);
    const QFileInfoList entries = directory.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                                                          QDir::Name);
    if (entries.size() != 1)
        return false;
    const QFileInfo entry = entries.first();
    return !entry.isSymLink() && entry.isFile() && entry.fileName().compare(QStringLiteral("assets.lua"), Qt::CaseInsensitive) == 0;
}

bool inspectMod(const QString &path, const QString &source, ModInfo *mod, QString *reason)
{
    const QFileInfo rootInfo(path);
    if (!rootInfo.isDir() || rootInfo.isSymLink()) {
        *reason = QStringLiteral("Not a normal directory");
        return false;
    }

    const QString root = canonicalOrAbsolute(path);
    QString assetsPath;
    QString dataPath;
    QDir directory(root);
    const QFileInfoList entries = directory.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                                                          QDir::Name);
    for (const QFileInfo &entry : entries) {
        const QString name = entry.fileName();
        if (entry.isSymLink()) {
            *reason = QStringLiteral("Symbolic links are not allowed in a mod folder");
            return false;
        }
        if (entry.isFile() && name.compare(QStringLiteral("assets.pak"), Qt::CaseInsensitive) == 0) {
            assetsPath = entry.absoluteFilePath();
        } else if (entry.isFile() && name.compare(QStringLiteral("data.cff"), Qt::CaseInsensitive) == 0) {
            dataPath = entry.absoluteFilePath();
        } else if (entry.isDir() && name.compare(QStringLiteral("script"), Qt::CaseInsensitive) == 0) {
            if (!onlyScriptAssetsLua(entry.absoluteFilePath())) {
                *reason = QStringLiteral("The script folder must contain only assets.lua");
                return false;
            }
        } else {
            *reason = QStringLiteral("Unexpected file or folder: %1").arg(name);
            return false;
        }
    }

    if (assetsPath.isEmpty()) {
        *reason = QStringLiteral("Required assets.pak is missing");
        return false;
    }

    ModInfo found;
    found.rootPath = root;
    found.name = rootInfo.fileName();
    found.source = source;
    found.assetsPath = assetsPath;
    found.assetsSize = QFileInfo(assetsPath).size();
    if (!fileMd5(assetsPath, &found.assetsMd5, reason))
        return false;
    if (!dataPath.isEmpty()) {
        found.dataPath = dataPath;
        found.dataSize = QFileInfo(dataPath).size();
        if (!fileMd5(dataPath, &found.dataMd5, reason))
            return false;
    }
    *mod = found;
    return true;
}

ScanResult scanMods(const QString &gamePath)
{
    ScanResult result;
    if (QFileInfo(QDir(gamePath).filePath(GameExecutable)).isFile() == false) {
        result.error = QStringLiteral("SpellForce.exe was not found in the selected game folder.");
        return result;
    }

    const QString apps = steamAppsForGame(gamePath);
    const QString localMods = QDir(gamePath).filePath(QStringLiteral("mod"));
    const QString workshopMods = apps.isEmpty() ? QString() : QDir(apps).filePath(QStringLiteral("workshop/content/") + SteamAppId);
    const QVector<QPair<QString, QString>> locations{
        {localMods, QStringLiteral("Game folder")},
        {workshopMods, QStringLiteral("Steam Workshop")}
    };
    QSet<QString> contentKeys;
    QSet<QString> rootsSeen;
    for (const auto &location : locations) {
        if (location.first.isEmpty() || !QFileInfo(location.first).isDir())
            continue;
        QDirIterator iterator(location.first, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::NoIteratorFlags);
        while (iterator.hasNext()) {
            const QString candidate = iterator.next();
            const QString root = canonicalOrAbsolute(candidate);
            if (rootsSeen.contains(root))
                continue;
            rootsSeen.insert(root);
            ModInfo mod;
            QString reason;
            if (!inspectMod(root, location.second, &mod, &reason)) {
                if (reason != QStringLiteral("Required assets.pak is missing"))
                    result.warnings.append(QStringLiteral("Skipped %1: %2").arg(QFileInfo(root).fileName(), reason));
                continue;
            }
            const QString key = mod.assetsMd5 + QLatin1Char(':') + mod.dataMd5;
            if (contentKeys.contains(key))
                continue;
            contentKeys.insert(key);
            result.mods.append(mod);
        }
    }
    std::sort(result.mods.begin(), result.mods.end(), [](const ModInfo &left, const ModInfo &right) {
        if (left.source != right.source)
            return left.source == QStringLiteral("Game folder");
        return QString::compare(left.name, right.name, Qt::CaseInsensitive) < 0;
    });
    return result;
}

QString escapeDesString(QString value)
{
    value.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return value;
}

void appendAvailableMods(QTextStream &stream, const QVector<ModInfo> &mods)
{
    stream << "\t\tNumOfMods = " << mods.size() << "\r\n";
    for (qsizetype i = 0; i < mods.size(); ++i) {
        const ModInfo &mod = mods.at(i);
        stream << "\t\t[M" << i << "]\r\n\t\t{\r\n";
        stream << "\t\t\tName = \"" << escapeDesString(mod.name) << "\"\r\n";
        stream << "\t\t\tLocation = \"" << escapeDesString(windowsPathForProton(mod.rootPath)) << "\"\r\n";
        stream << "\t\t\tAssetsSize = " << mod.assetsSize << "\r\n";
        stream << "\t\t\tAssetsMD5 = \"" << mod.assetsMd5 << "\"\r\n";
        if (!mod.dataPath.isEmpty()) {
            stream << "\t\t\tDataSize = " << mod.dataSize << "\r\n";
            stream << "\t\t\tDataMD5 = \"" << mod.dataMd5 << "\"\r\n";
        }
        stream << "\t\t}\r\n";
    }
}

bool appendInstalledMods(QTextStream &stream, const QVector<ModInfo> &available,
                         const QVector<ModInfo> &active, QString *error)
{
    stream << "\t\tNumOfMods = " << active.size() << "\r\n";
    for (qsizetype i = 0; i < active.size(); ++i) {
        const ModInfo &mod = active.at(i);
        qsizetype availableId = -1;
        for (qsizetype j = 0; j < available.size(); ++j) {
            if (available.at(j).rootPath == mod.rootPath) {
                availableId = j;
                break;
            }
        }
        if (availableId < 0) {
            *error = QStringLiteral("Cannot apply %1 because it is missing from the available mod list.").arg(mod.name);
            return false;
        }
        stream << "\t\t[M" << i << "]\r\n\t\t{\r\n";
        stream << "\t\t\tID = " << availableId << "\r\n";
        stream << "\t\t}\r\n";
    }
    return true;
}

bool writeConfig(const QString &gamePath, const QVector<ModInfo> &available, const QVector<ModInfo> &active, QString *error)
{
    const QString configPath = QDir(gamePath).filePath(QStringLiteral("mod/config.des"));
    QDir().mkpath(QFileInfo(configPath).absolutePath());
    QSaveFile file(configPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *error = QStringLiteral("Could not write %1: %2").arg(configPath, file.errorString());
        return false;
    }
    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    stream << "[ModData]\r\n{\r\n";
    stream << "\t[AvailableMods]\r\n\t{\r\n";
    appendAvailableMods(stream, available);
    stream << "\t}\r\n\t\r\n";
    stream << "\t[InstalledMods]\r\n\t{\r\n";
    if (!appendInstalledMods(stream, available, active, error)) {
        file.cancelWriting();
        return false;
    }
    stream << "\t}\r\n}\r\n";
    stream.flush();
    if (stream.status() != QTextStream::Ok || !file.commit()) {
        *error = QStringLiteral("Could not finish writing %1: %2").arg(configPath, file.errorString());
        return false;
    }
    return true;
}

QStringList installedNamesFromConfig(const QString &gamePath)
{
    QFile file(QDir(gamePath).filePath(QStringLiteral("mod/config.des")));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    const QString content = QString::fromUtf8(file.readAll());
    auto sectionBody = [&content](const QString &sectionName) {
        const qsizetype sectionStart = content.indexOf(QStringLiteral("[") + sectionName + QLatin1Char(']'), 0,
                                                       Qt::CaseInsensitive);
        if (sectionStart < 0)
            return QString();
        const qsizetype opening = content.indexOf(QLatin1Char('{'), sectionStart);
        if (opening < 0)
            return QString();
        int depth = 0;
        for (qsizetype end = opening; end < content.size(); ++end) {
            if (content.at(end) == QLatin1Char('{')) {
                ++depth;
            } else if (content.at(end) == QLatin1Char('}')) {
                --depth;
                if (depth == 0)
                    return content.mid(opening + 1, end - opening - 1);
            }
        }
        return QString();
    };
    auto modEntries = [](const QString &section) {
        QVector<QPair<int, QString>> entries;
        const QRegularExpression entryRegex(QStringLiteral("\\[M(\\d+)\\]\\s*\\{([^{}]*)\\}"),
                                            QRegularExpression::CaseInsensitiveOption);
        auto match = entryRegex.globalMatch(section);
        while (match.hasNext()) {
            const auto entry = match.next();
            entries.append({entry.captured(1).toInt(), entry.captured(2)});
        }
        return entries;
    };
    auto readName = [](const QString &entry) {
        const QRegularExpression nameRegex(QStringLiteral("Name\\s*=\\s*\\\"((?:\\\\.|[^\\\"])*)\\\""),
                                           QRegularExpression::CaseInsensitiveOption);
        const auto match = nameRegex.match(entry);
        QString name = match.hasMatch() ? match.captured(1) : QString();
        name.replace(QStringLiteral("\\\""), QStringLiteral("\""));
        return name;
    };

    QMap<int, QString> availableNames;
    for (const auto &entry : modEntries(sectionBody(QStringLiteral("AvailableMods"))))
        availableNames.insert(entry.first, readName(entry.second));

    QStringList names;
    const QRegularExpression idRegex(QStringLiteral("\\bID\\s*=\\s*(-?\\d+)"), QRegularExpression::CaseInsensitiveOption);
    for (const auto &entry : modEntries(sectionBody(QStringLiteral("InstalledMods")))) {
        const auto idMatch = idRegex.match(entry.second);
        if (idMatch.hasMatch()) {
            const QString name = availableNames.value(idMatch.captured(1).toInt());
            if (!name.isEmpty())
                names.append(name);
            continue;
        }
        const QString name = readName(entry.second);
        if (!name.isEmpty())
            names.append(name);
    }
    return names;
}

QString selectedProtonName()
{
    QStringList configCandidates{
        QDir::homePath() + QStringLiteral("/.local/share/Steam/config/config.vdf"),
        QDir::homePath() + QStringLiteral("/.steam/steam/config/config.vdf"),
        QDir::homePath() + QStringLiteral("/.steam/root/config/config.vdf")
    };
    const QRegularExpression appBlock(QStringLiteral("\\\"39540\\\"\\s*\\{([^}]*)\\}"), QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpression nameRegex(QStringLiteral("\\\"name\\\"\\s*\\\"([^\\\"]+)\\\""), QRegularExpression::CaseInsensitiveOption);
    for (const QString &path : configCandidates) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QString content = QString::fromUtf8(file.readAll());
        const qsizetype mappingIndex = content.indexOf(QStringLiteral("CompatToolMapping"), 0, Qt::CaseInsensitive);
        if (mappingIndex < 0)
            continue;
        const auto appMatch = appBlock.match(content, mappingIndex);
        if (!appMatch.hasMatch())
            continue;
        const auto nameMatch = nameRegex.match(appMatch.captured(1));
        if (nameMatch.hasMatch())
            return nameMatch.captured(1);
    }
    return {};
}

QString protonExecutable(const QStringList &steamLibraryRoots)
{
    struct Candidate {
        QString path;
        QString toolName;
    };
    QVector<Candidate> candidates;
    const QString preferred = selectedProtonName();
    for (const QString &root : steamLibraryRoots) {
        const QString common = QDir(root).filePath(QStringLiteral("steamapps/common"));
        QDir commonDir(common);
        const QFileInfoList directories = commonDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &directory : directories) {
            if (!directory.fileName().startsWith(QStringLiteral("Proton"), Qt::CaseInsensitive))
                continue;
            const QString executable = QDir(directory.absoluteFilePath()).filePath(QStringLiteral("proton"));
            if (QFileInfo(executable).isFile())
                candidates.append({executable, directory.fileName()});
        }
        const QString compatTools = QDir(root).filePath(QStringLiteral("compatibilitytools.d"));
        QDir compatDir(compatTools);
        const QFileInfoList tools = compatDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &tool : tools) {
            const QString executable = QDir(tool.absoluteFilePath()).filePath(QStringLiteral("proton"));
            if (QFileInfo(executable).isFile())
                candidates.append({executable, tool.fileName()});
        }
    }
    if (!preferred.isEmpty()) {
        QString version;
        const QRegularExpression versionRegex(QStringLiteral("(\\d+)"));
        const auto match = versionRegex.match(preferred);
        if (match.hasMatch())
            version = match.captured(1);
        for (const Candidate &candidate : candidates) {
            if (candidate.toolName.compare(preferred, Qt::CaseInsensitive) == 0
                || (!version.isEmpty() && candidate.toolName.contains(version)))
                return candidate.path;
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate &left, const Candidate &right) {
        return left.toolName > right.toolName;
    });
    return candidates.isEmpty() ? QString() : candidates.first().path;
}

bool launchWithProton(const QString &gamePath, QString *error)
{
    const QStringList roots = steamRoots();
    const QString proton = protonExecutable(roots);
    if (proton.isEmpty()) {
        *error = QStringLiteral("Could not find an installed Proton tool. Apply the mod list, then launch SpellForce from Steam.");
        return false;
    }
    const QString apps = steamAppsForGame(gamePath);
    if (apps.isEmpty()) {
        *error = QStringLiteral("The selected game folder is not inside a Steam library.");
        return false;
    }
    const QString compatData = QDir(apps).filePath(QStringLiteral("compatdata/") + SteamAppId);
    const QString exe = QDir(gamePath).filePath(GameExecutable);
    if (!QFileInfo(exe).isFile()) {
        *error = QStringLiteral("Could not find game executable: %1").arg(exe);
        return false;
    }

    QString steamRoot = roots.isEmpty() ? QString() : roots.first();
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), steamRoot);
    environment.insert(QStringLiteral("STEAM_COMPAT_DATA_PATH"), compatData);
    environment.insert(QStringLiteral("STEAM_COMPAT_INSTALL_PATH"), canonicalOrAbsolute(gamePath));
    environment.insert(QStringLiteral("STEAM_COMPAT_TOOL_PATH"), QFileInfo(proton).absolutePath());
    environment.insert(QStringLiteral("STEAM_COMPAT_APP_ID"), SteamAppId);
    environment.insert(QStringLiteral("SteamAppId"), SteamAppId);
    environment.insert(QStringLiteral("SteamGameId"), SteamAppId);

    QProcess process;
    process.setProgram(proton);
    process.setArguments({QStringLiteral("run"), exe});
    process.setWorkingDirectory(gamePath);
    process.setProcessEnvironment(environment);
    if (!process.startDetached()) {
        *error = QStringLiteral("Could not start SpellForce through Proton: %1").arg(process.errorString());
        return false;
    }
    return true;
}

QString modLabel(const ModInfo &mod)
{
    if (mod.source == QStringLiteral("Steam Workshop"))
        return QStringLiteral("%1  ·  Workshop").arg(mod.name);
    return QStringLiteral("%1  ·  Local").arg(mod.name);
}

} // namespace

class MainWindow final : public QMainWindow {
public:
    MainWindow()
    {
        setWindowTitle(QStringLiteral("SpellForce 1 Mod Launcher (Linux)"));
        setWindowIcon(QIcon(QStringLiteral(":/icons/spellforce-mod-launcher.png")));
        resize(900, 590);
        QSettings settings;
        m_gamePath = settings.value(QStringLiteral("gamePath")).toString();
        if (QFileInfo(QDir(m_gamePath).filePath(GameExecutable)).isFile() == false)
            m_gamePath = findGameDirectory();

        auto *tabs = new QTabWidget(this);
        tabs->addTab(makeModLoaderPage(), QStringLiteral("Mod Loader"));
        tabs->addTab(makeWorkshopPage(), QStringLiteral("Steam Workshop"));
        setCentralWidget(tabs);

        m_scanWatcher = new QFutureWatcher<ScanResult>(this);
        connect(m_scanWatcher, &QFutureWatcher<ScanResult>::finished, this, [this] { finishScan(); });
        updateGamePathDisplay();
        refreshMods();
    }

private:
    QWidget *makeModLoaderPage()
    {
        auto *page = new QWidget(this);
        auto *layout = new QVBoxLayout(page);

        auto *pathRow = new QHBoxLayout;
        pathRow->addWidget(new QLabel(QStringLiteral("Game folder:"), page));
        m_pathDisplay = new QLineEdit(page);
        m_pathDisplay->setReadOnly(true);
        pathRow->addWidget(m_pathDisplay, 1);
        auto *browse = new QPushButton(QStringLiteral("Choose…"), page);
        auto *refresh = new QPushButton(QStringLiteral("Refresh"), page);
        pathRow->addWidget(browse);
        pathRow->addWidget(refresh);
        layout->addLayout(pathRow);
        connect(browse, &QPushButton::clicked, this, [this] { chooseGameFolder(); });
        connect(refresh, &QPushButton::clicked, this, [this] { refreshMods(); });

        auto *splitter = new QSplitter(Qt::Horizontal, page);
        auto *availableGroup = new QGroupBox(QStringLiteral("Available mods"), splitter);
        auto *availableLayout = new QVBoxLayout(availableGroup);
        m_available = new QListWidget(availableGroup);
        m_available->setSelectionMode(QAbstractItemView::SingleSelection);
        availableLayout->addWidget(m_available);

        auto *movePanel = new QWidget(splitter);
        auto *moveLayout = new QVBoxLayout(movePanel);
        moveLayout->addStretch(1);
        m_addButton = new QPushButton(QStringLiteral("Add →"), movePanel);
        m_removeButton = new QPushButton(QStringLiteral("← Remove"), movePanel);
        m_upButton = new QPushButton(QStringLiteral("Move up"), movePanel);
        m_downButton = new QPushButton(QStringLiteral("Move down"), movePanel);
        moveLayout->addWidget(m_addButton);
        moveLayout->addWidget(m_removeButton);
        moveLayout->addSpacing(14);
        moveLayout->addWidget(m_upButton);
        moveLayout->addWidget(m_downButton);
        moveLayout->addStretch(1);

        auto *activeGroup = new QGroupBox(QStringLiteral("Active mods (top loads first)"), splitter);
        auto *activeLayout = new QVBoxLayout(activeGroup);
        m_active = new QListWidget(activeGroup);
        m_active->setDragDropMode(QAbstractItemView::InternalMove);
        m_active->setDefaultDropAction(Qt::MoveAction);
        activeLayout->addWidget(m_active);

        splitter->addWidget(availableGroup);
        splitter->addWidget(movePanel);
        splitter->addWidget(activeGroup);
        splitter->setStretchFactor(0, 1);
        splitter->setStretchFactor(2, 1);
        layout->addWidget(splitter, 1);

        connect(m_addButton, &QPushButton::clicked, this, [this] { addSelected(); });
        connect(m_removeButton, &QPushButton::clicked, this, [this] { removeSelected(); });
        connect(m_upButton, &QPushButton::clicked, this, [this] { moveActive(-1); });
        connect(m_downButton, &QPushButton::clicked, this, [this] { moveActive(1); });
        connect(m_available, &QListWidget::itemDoubleClicked, this, [this] { addSelected(); });
        connect(m_active, &QListWidget::itemDoubleClicked, this, [this] { removeSelected(); });
        connect(m_available, &QListWidget::itemSelectionChanged, this, [this] { updateButtonState(); });
        connect(m_active, &QListWidget::itemSelectionChanged, this, [this] { updateButtonState(); });

        auto *bottom = new QHBoxLayout;
        m_status = new QLabel(QStringLiteral("Ready"), page);
        m_status->setWordWrap(true);
        bottom->addWidget(m_status, 1);
        auto *apply = new QPushButton(QStringLiteral("Apply"), page);
        auto *launch = new QPushButton(QStringLiteral("Launch game"), page);
        bottom->addWidget(apply);
        bottom->addWidget(launch);
        layout->addLayout(bottom);
        connect(apply, &QPushButton::clicked, this, [this] { applyMods(true); });
        connect(launch, &QPushButton::clicked, this, [this] { launchGame(); });
        updateButtonState();
        return page;
    }

    QWidget *makeWorkshopPage()
    {
        auto *page = new QWidget(this);
        auto *layout = new QVBoxLayout(page);
        auto *info = new QLabel(
            QStringLiteral("Subscribe to SpellForce mods in Steam. This launcher scans the installed Workshop folders when you press Refresh on the Mod Loader tab.\n\n"
                           "Workshop item titles are not stored with the downloaded files, so they are shown by item ID. You can open the Workshop page below."), page);
        info->setWordWrap(true);
        layout->addWidget(info);
        auto *open = new QPushButton(QStringLiteral("Open SpellForce Workshop in browser"), page);
        auto *folder = new QPushButton(QStringLiteral("Open installed Workshop folder"), page);
        layout->addWidget(open, 0, Qt::AlignLeft);
        layout->addWidget(folder, 0, Qt::AlignLeft);
        layout->addStretch(1);
        connect(open, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://steamcommunity.com/app/39540/workshop/")));
        });
        connect(folder, &QPushButton::clicked, this, [this] {
            const QString apps = steamAppsForGame(m_gamePath);
            if (apps.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("Steam library not found"),
                                     QStringLiteral("The selected game folder is not inside a Steam library."));
                return;
            }
            const QString folderPath = QDir(apps).filePath(QStringLiteral("workshop/content/") + SteamAppId);
            QDir().mkpath(folderPath);
            QDesktopServices::openUrl(QUrl::fromLocalFile(folderPath));
        });
        return page;
    }

    void updateGamePathDisplay()
    {
        m_pathDisplay->setText(m_gamePath);
        m_pathDisplay->setToolTip(m_gamePath);
    }

    void chooseGameFolder()
    {
        const QString selected = QFileDialog::getExistingDirectory(this, QStringLiteral("Select SpellForce 1 game folder"), m_gamePath);
        if (selected.isEmpty())
            return;
        if (!QFileInfo(QDir(selected).filePath(GameExecutable)).isFile()) {
            QMessageBox::warning(this, QStringLiteral("Invalid game folder"),
                                 QStringLiteral("Choose the folder containing %1.").arg(GameExecutable));
            return;
        }
        m_gamePath = canonicalOrAbsolute(selected);
        QSettings().setValue(QStringLiteral("gamePath"), m_gamePath);
        updateGamePathDisplay();
        refreshMods();
    }

    QStringList activeNames() const
    {
        QStringList names;
        for (int row = 0; row < m_active->count(); ++row)
            names.append(m_active->item(row)->data(Qt::UserRole + 1).toString());
        return names;
    }

    void refreshMods()
    {
        if (m_scanWatcher->isRunning())
            return;
        if (m_gamePath.isEmpty() || !QFileInfo(QDir(m_gamePath).filePath(GameExecutable)).isFile()) {
            m_status->setText(QStringLiteral("Choose the SpellForce Platinum Edition game folder."));
            return;
        }
        m_savedActiveNames = activeNames();
        if (m_savedActiveNames.isEmpty())
            m_savedActiveNames = installedNamesFromConfig(m_gamePath);
        m_available->clear();
        m_active->clear();
        m_status->setText(QStringLiteral("Scanning local and Steam Workshop mods…"));
        m_scanWatcher->setFuture(QtConcurrent::run([path = m_gamePath] { return scanMods(path); }));
    }

    void finishScan()
    {
        const ScanResult result = m_scanWatcher->result();
        if (!result.error.isEmpty()) {
            m_status->setText(result.error);
            updateButtonState();
            return;
        }
        m_mods = result.mods;
        QSet<QString> added;
        for (const QString &name : m_savedActiveNames) {
            for (const ModInfo &mod : m_mods) {
                if (mod.name == name && !added.contains(mod.rootPath)) {
                    addToList(m_active, mod);
                    added.insert(mod.rootPath);
                    break;
                }
            }
        }
        for (const ModInfo &mod : m_mods) {
            if (!added.contains(mod.rootPath))
                addToList(m_available, mod);
        }
        QString status = QStringLiteral("Found %1 valid mod(s). Workshop folders are scanned directly; no copy is needed.").arg(m_mods.size());
        if (!result.warnings.isEmpty())
            status += QStringLiteral(" Skipped %1 invalid folder(s).").arg(result.warnings.size());
        m_status->setText(status);
        updateButtonState();
    }

    void addToList(QListWidget *list, const ModInfo &mod)
    {
        auto *item = new QListWidgetItem(modLabel(mod), list);
        item->setData(Qt::UserRole, mod.rootPath);
        item->setData(Qt::UserRole + 1, mod.name);
        item->setToolTip(QStringLiteral("%1\nAssets: %2 bytes\n%3")
                             .arg(mod.rootPath)
                             .arg(mod.assetsSize)
                             .arg(mod.dataPath.isEmpty() ? QStringLiteral("No data.cff") : QStringLiteral("Includes data.cff")));
    }

    const ModInfo *modForRoot(const QString &root) const
    {
        for (const ModInfo &mod : m_mods) {
            if (mod.rootPath == root)
                return &mod;
        }
        return nullptr;
    }

    void addSelected()
    {
        const int row = m_available->currentRow();
        if (row < 0)
            return;
        QListWidgetItem *item = m_available->takeItem(row);
        const ModInfo *mod = modForRoot(item->data(Qt::UserRole).toString());
        if (mod) {
            addToList(m_active, *mod);
            m_active->setCurrentRow(m_active->count() - 1);
        }
        delete item;
        updateButtonState();
    }

    void removeSelected()
    {
        const int row = m_active->currentRow();
        if (row < 0)
            return;
        QListWidgetItem *item = m_active->takeItem(row);
        const ModInfo *mod = modForRoot(item->data(Qt::UserRole).toString());
        if (mod) {
            addToList(m_available, *mod);
            m_available->setCurrentRow(m_available->count() - 1);
        }
        delete item;
        updateButtonState();
    }

    void moveActive(int direction)
    {
        const int row = m_active->currentRow();
        const int destination = row + direction;
        if (row < 0 || destination < 0 || destination >= m_active->count())
            return;
        QListWidgetItem *item = m_active->takeItem(row);
        m_active->insertItem(destination, item);
        m_active->setCurrentRow(destination);
    }

    QVector<ModInfo> activeMods() const
    {
        QVector<ModInfo> active;
        for (int row = 0; row < m_active->count(); ++row) {
            const ModInfo *mod = modForRoot(m_active->item(row)->data(Qt::UserRole).toString());
            if (mod)
                active.append(*mod);
        }
        return active;
    }

    bool applyMods(bool showSuccess)
    {
        if (m_mods.isEmpty() && m_scanWatcher->isRunning()) {
            QMessageBox::information(this, QStringLiteral("Still scanning"), QStringLiteral("Wait for the mod scan to finish, then apply again."));
            return false;
        }
        QString error;
        if (!writeConfig(m_gamePath, m_mods, activeMods(), &error)) {
            m_status->setText(error);
            QMessageBox::critical(this, QStringLiteral("Could not apply mods"), error);
            return false;
        }
        m_status->setText(QStringLiteral("Changes applied to mod/config.des"));
        if (showSuccess)
            QMessageBox::information(this, QStringLiteral("Mods applied"), QStringLiteral("Changes applied. The selected order is saved in mod/config.des."));
        return true;
    }

    void launchGame()
    {
        if (!applyMods(false))
            return;
        QString error;
        if (!launchWithProton(m_gamePath, &error)) {
            QMessageBox::critical(this, QStringLiteral("Launch failed"), error);
            m_status->setText(error);
            return;
        }
        m_status->setText(QStringLiteral("Launching SpellForce through Proton…"));
    }

    void updateButtonState()
    {
        if (!m_addButton)
            return;
        m_addButton->setEnabled(m_available && m_available->currentRow() >= 0);
        m_removeButton->setEnabled(m_active && m_active->currentRow() >= 0);
        const int row = m_active ? m_active->currentRow() : -1;
        m_upButton->setEnabled(row > 0);
        m_downButton->setEnabled(row >= 0 && row + 1 < m_active->count());
    }

    QString m_gamePath;
    QVector<ModInfo> m_mods;
    QStringList m_savedActiveNames;
    QLineEdit *m_pathDisplay = nullptr;
    QListWidget *m_available = nullptr;
    QListWidget *m_active = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_addButton = nullptr;
    QPushButton *m_removeButton = nullptr;
    QPushButton *m_upButton = nullptr;
    QPushButton *m_downButton = nullptr;
    QFutureWatcher<ScanResult> *m_scanWatcher = nullptr;
};

int main(int argc, char *argv[])
{
    bool terminalMode = false;
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "--list-mods" || QByteArray(argv[i]) == "--version" || QByteArray(argv[i]) == "-h" || QByteArray(argv[i]) == "--help") {
            terminalMode = true;
            break;
        }
    }
    if (terminalMode)
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SpellForceTools"));
    QCoreApplication::setApplicationName(QStringLiteral("SpellForceModLauncherLinux"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption listOption(QStringLiteral("list-mods"), QStringLiteral("List valid local and Workshop mods, then exit."));
    const QCommandLineOption gameOption(QStringLiteral("game-dir"), QStringLiteral("SpellForce game folder."), QStringLiteral("DIR"));
    parser.addOption(listOption);
    parser.addOption(gameOption);
    parser.process(app);
    if (parser.isSet(listOption)) {
        const QString gamePath = parser.isSet(gameOption) ? parser.value(gameOption) : findGameDirectory();
        const ScanResult result = scanMods(gamePath);
        if (!result.error.isEmpty()) {
            QTextStream(stderr) << result.error << Qt::endl;
            return 2;
        }
        QTextStream output(stdout);
        for (const ModInfo &mod : result.mods)
            output << mod.source << '\t' << mod.name << '\t' << mod.rootPath << '\t' << mod.assetsSize << " bytes\n";
        for (const QString &warning : result.warnings)
            QTextStream(stderr) << warning << Qt::endl;
        return 0;
    }
    MainWindow window;
    window.show();
    return app.exec();
}
