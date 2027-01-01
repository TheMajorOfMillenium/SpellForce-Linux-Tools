#include "converter.h"

#include <QApplication>
#include <QCheckBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMainWindow>
#include <QMimeData>
#include <QIcon>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

#include <cstdio>

namespace {

QStringList localPaths(const QList<QUrl> &urls)
{
    QStringList paths;
    for (const QUrl &url : urls) if (url.isLocalFile()) paths.append(url.toLocalFile());
    return paths;
}

class MainWindow final : public QMainWindow {
public:
    MainWindow()
    {
        setWindowTitle(QStringLiteral("SpellForce FBX Tool"));
        setMinimumSize(720, 520);
        setAcceptDrops(true);

        auto *central = new QWidget(this);
        auto *layout = new QVBoxLayout(central);
        auto *title = new QLabel(QStringLiteral("SpellForce FBX Tool"), central);
        QFont titleFont = title->font();
        titleFont.setPointSize(titleFont.pointSize() + 5);
        titleFont.setBold(true);
        title->setFont(titleFont);
        auto *hint = new QLabel(QStringLiteral("Drop .msb, .bor, .bob, or .fbx files here. Matching .msb/.bor pairs are exported as rigged models."), central);
        hint->setWordWrap(true);
        layout->addWidget(title);
        layout->addWidget(hint);

        auto *buttons = new QHBoxLayout;
        auto *addButton = new QPushButton(QStringLiteral("Add files…"), central);
        auto *removeButton = new QPushButton(QStringLiteral("Remove selected"), central);
        auto *clearButton = new QPushButton(QStringLiteral("Clear list"), central);
        buttons->addWidget(addButton);
        buttons->addWidget(removeButton);
        buttons->addWidget(clearButton);
        buttons->addStretch(1);
        layout->addLayout(buttons);

        files_ = new QListWidget(central);
        files_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        files_->setAcceptDrops(false);
        layout->addWidget(files_, 1);

        auto *options = new QHBoxLayout;
        invertUv_ = new QCheckBox(QStringLiteral("Invert UV"), central);
        invertNormals_ = new QCheckBox(QStringLiteral("Invert normals"), central);
        options->addWidget(invertUv_);
        options->addWidget(invertNormals_);
        options->addStretch(1);
        convertButton_ = new QPushButton(QStringLiteral("Convert selected files"), central);
        convertButton_->setDefault(true);
        options->addWidget(convertButton_);
        layout->addLayout(options);

        log_ = new QPlainTextEdit(central);
        log_->setReadOnly(true);
        log_->setPlaceholderText(QStringLiteral("Conversion messages will appear here."));
        log_->setMaximumBlockCount(1000);
        layout->addWidget(log_, 1);
        setCentralWidget(central);

        connect(addButton, &QPushButton::clicked, this, [this] { addFiles(); });
        connect(removeButton, &QPushButton::clicked, this, [this] { removeSelected(); });
        connect(clearButton, &QPushButton::clicked, files_, &QListWidget::clear);
        connect(convertButton_, &QPushButton::clicked, this, [this] { convert(); });
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override
    {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
    }

    void dropEvent(QDropEvent *event) override
    {
        addPaths(localPaths(event->mimeData()->urls()));
        event->acceptProposedAction();
    }

private:
    void addFiles()
    {
        const QStringList paths = QFileDialog::getOpenFileNames(
            this, QStringLiteral("Choose SpellForce model files"), QString(),
            QStringLiteral("SpellForce and FBX files (*.msb *.bor *.bob *.fbx);;All files (*)"));
        addPaths(paths);
    }

    void addPaths(const QStringList &paths)
    {
        QSet<QString> existing;
        for (int i = 0; i < files_->count(); ++i) existing.insert(files_->item(i)->data(Qt::UserRole).toString());
        for (const QString &path : paths) {
            QFileInfo info(path);
            if (!info.isFile()) continue;
            const QString absolute = info.absoluteFilePath();
            if (existing.contains(absolute)) continue;
            const QString suffix = info.suffix().toLower();
            if (suffix != QStringLiteral("msb") && suffix != QStringLiteral("bor") && suffix != QStringLiteral("bob") && suffix != QStringLiteral("fbx")) continue;
            auto *item = new QListWidgetItem(QStringLiteral("%1    —    %2").arg(info.fileName(), info.absolutePath()), files_);
            item->setData(Qt::UserRole, absolute);
            existing.insert(absolute);
        }
    }

    void removeSelected()
    {
        const auto selected = files_->selectedItems();
        for (QListWidgetItem *item : selected) delete item;
    }

    void convert()
    {
        QStringList paths;
        for (int i = 0; i < files_->count(); ++i) paths.append(files_->item(i)->data(Qt::UserRole).toString());
        sf::ConverterOptions options;
        options.invertUv = invertUv_->isChecked();
        options.invertNormals = invertNormals_->isChecked();
        log_->appendPlainText(QStringLiteral("Starting conversion…"));
        const QStringList result = sf::convertFiles(paths, options);
        for (const QString &line : result) log_->appendPlainText(line);
        log_->appendPlainText(QString());
    }

    QListWidget *files_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
    QCheckBox *invertUv_ = nullptr;
    QCheckBox *invertNormals_ = nullptr;
    QPushButton *convertButton_ = nullptr;
};

bool looksLikeFileArgument(const QString &arg)
{
    const QString suffix = QFileInfo(arg).suffix().toLower();
    return suffix == QStringLiteral("msb") || suffix == QStringLiteral("bor") ||
           suffix == QStringLiteral("bob") || suffix == QStringLiteral("fbx");
}

} // namespace

int main(int argc, char **argv)
{
    bool hasFileArgument = false;
    for (int i = 1; i < argc; ++i) if (looksLikeFileArgument(QString::fromLocal8Bit(argv[i]))) hasFileArgument = true;
    if (hasFileArgument) qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("SpellForce FBX Tool"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/spellforce-fbx-tool.svg")));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Convert SpellForce 1 meshes and animations to and from FBX."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption invertUv(QStringList{QStringLiteral("u"), QStringLiteral("invert-uv")}, QStringLiteral("Invert UV coordinates."));
    const QCommandLineOption invertNormals(QStringList{QStringLiteral("n"), QStringLiteral("invert-normal")}, QStringLiteral("Invert vertex normals."));
    parser.addOption(invertUv);
    parser.addOption(invertNormals);
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral(".msb, .bor, .bob, or .fbx files to convert."), QStringLiteral("[files…]"));
    parser.process(app);

    const QStringList inputs = parser.positionalArguments();
    if (!inputs.isEmpty()) {
        sf::ConverterOptions options;
        options.invertUv = parser.isSet(invertUv);
        options.invertNormals = parser.isSet(invertNormals);
        const QStringList messages = sf::convertFiles(inputs, options);
        QTextStream output(stdout);
        bool failed = false;
        for (const QString &line : messages) {
            output << line << Qt::endl;
            if (line.contains(QStringLiteral(": Cannot"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral(": Invalid"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral(": Failed"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral("does not match"), Qt::CaseInsensitive)) failed = true;
        }
        return failed ? 1 : 0;
    }

    MainWindow window;
    window.show();
    return app.exec();
}
