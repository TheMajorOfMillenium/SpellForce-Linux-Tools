#include "cff.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTextStream>
#include <QToolBar>
#include <QVBoxLayout>
#include <functional>
#include <memory>
#include <stdexcept>

namespace {
QString usage() {
    return R"(SpellForce CFF Tool for Linux

  spellforce-cff-tool                       Open the desktop application
  spellforce-cff-tool FILE.cff              Open a database in the application
  spellforce-cff-tool l FILE.cff            List chunks
  spellforce-cff-tool u FILE.cff SELECT [export_raw] [--dir DIRECTORY]
  spellforce-cff-tool p FILE.cff SELECT [--raw] [--dir DIRECTORY]
  spellforce-cff-tool d BASE.cff MODIFIED.cff [OUTPUT.cff]

SELECT is a, iN, tN or nName. The default directory is FILE.cff.data.
The default diff output is MODIFIED.cff.data/output.cff.
)";
}
void busy(const std::function<void()> &fn) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try { fn(); } catch (...) { QApplication::restoreOverrideCursor(); throw; }
    QApplication::restoreOverrideCursor();
}
class Window : public QMainWindow {
    cff::Database db;
    QString current;
    QTableWidget *table;
    QCheckBox *all;
    QLabel *status;
    void action(const std::function<void()> &fn) {
        try { fn(); }
        catch (const std::exception &e) { QMessageBox::critical(this,"CFF Tool",QString::fromUtf8(e.what())); }
    }
    void openFile(const QString &path) {
        if (path.isEmpty()) return;
        cff::Database next;
        busy([&]{ next=cff::read(path); });
        db=std::move(next); current=path; refresh();
    }
    void refresh() {
        table->setRowCount(db.chunks.size());
        for (int i=0;i<db.chunks.size();++i) {
            const auto &c=db.chunks[i];
            const QStringList values={QString::number(i),QString::number(c.type),cff::name(c.type),
                QString("%1 / %2").arg(c.sub).arg(c.version),QString::number(c.data.size())};
            for (int col=0;col<values.size();++col) table->setItem(i,col,new QTableWidgetItem(values[col]));
        }
        status->setText(current.isEmpty()?"Open a GameData.cff file to begin.":
                        QString("%1   ·   %2 chunks").arg(current).arg(db.chunks.size()));
        setWindowTitle(current.isEmpty()?"SpellForce CFF Tool":QFileInfo(current).fileName()+" — SpellForce CFF Tool");
    }
    cff::Selection selected() {
        if (all->isChecked()) return {};
        int row=table->currentRow();
        if (row<0) throw std::runtime_error("Select a chunk first.");
        return cff::selection(QString("i%1").arg(row));
    }
    void exportData(bool raw) {
        if (current.isEmpty()) return;
        auto sel=selected();
        QString dir=QFileDialog::getExistingDirectory(this,"Choose export directory",QFileInfo(current).absolutePath());
        if (dir.isEmpty()) return;
        if (!QDir(dir).entryList({"*.xml","*.bin"},QDir::Files).isEmpty() &&
            QMessageBox::question(this,"Replace exports?","Matching files in this directory will be replaced. Continue?")!=QMessageBox::Yes) return;
        busy([&]{ cff::extract(db,dir,sel,raw); });
        status->setText("Exported to "+dir);
    }
    void importData(bool raw) {
        QString dir=QFileDialog::getExistingDirectory(this,"Choose chunk directory",
                        current.isEmpty()?QString():cff::defaultDirectory(current));
        if (dir.isEmpty()) return;
        QString out=QFileDialog::getSaveFileName(this,"Save database as",current.isEmpty()?"GameData.cff":current,
                                                 "CFF databases (*.cff);;All files (*)");
        if (out.isEmpty()) return;
        auto next=db;
        busy([&]{ cff::import(next,dir,{},raw); cff::write(out,next); });
        db=std::move(next); current=out; refresh();
    }
    void diffData() {
        if (current.isEmpty()) return;
        QString modified=QFileDialog::getOpenFileName(this,"Choose modified database",QFileInfo(current).absolutePath(),
                                                       "CFF databases (*.cff);;All files (*)");
        if (modified.isEmpty()) return;
        QString out=QFileDialog::getSaveFileName(this,"Save difference file","data.cff",
                                                  "CFF databases (*.cff);;All files (*)");
        if (out.isEmpty()) return;
        busy([&]{ cff::write(out,cff::difference(db,cff::read(modified))); });
        status->setText("Difference saved to "+out);
    }
public:
    explicit Window(const QString &initial) {
        setWindowIcon(QIcon(":/assets/spellforce-cff-tool.png"));
        resize(850,580);
        auto *bar=addToolBar("Database"); bar->setMovable(false);
        auto add=[&](const QString &label,const std::function<void()> &fn) {
            auto *a=bar->addAction(label); connect(a,&QAction::triggered,this,[this,fn]{ action(fn); });
        };
        add("Open…",[this]{
            openFile(QFileDialog::getOpenFileName(this,"Open CFF database",QString(),"CFF databases (*.cff);;All files (*)"));
        });
        bar->addSeparator();
        add("Export XML…",[this]{ exportData(false); });
        add("Export raw…",[this]{ exportData(true); });
        bar->addSeparator();
        add("Import XML…",[this]{ importData(false); });
        add("Import raw…",[this]{ importData(true); });
        add("Create diff…",[this]{ diffData(); });
        auto *central=new QWidget(this); auto *layout=new QVBoxLayout(central);
        status=new QLabel; status->setTextInteractionFlags(Qt::TextSelectableByMouse); layout->addWidget(status);
        all=new QCheckBox("Export all chunks"); all->setChecked(true); layout->addWidget(all);
        table=new QTableWidget(central); table->setColumnCount(5);
        table->setHorizontalHeaderLabels({"Index","Type","Name","Subtype / version","Bytes"});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide(); table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setStretchLastSection(true); layout->addWidget(table);
        connect(table,&QTableWidget::cellClicked,this,[this](int,int){ all->setChecked(false); });
        setCentralWidget(central); refresh();
        if (!initial.isEmpty()) action([&]{ openFile(initial); });
    }
};
int cli(QStringList args) {
    QTextStream out(stdout), err(stderr);
    try {
        if (args.isEmpty() || args[0]=="--help" || args[0]=="-h") { out << usage(); return 0; }
        if (args[0]=="--version") { out << "SpellForce CFF Tool 1.0\n"; return 0; }
        const QString command=args.takeFirst().toLower();
        QString dir; bool raw=false;
        for (int i=0;i<args.size();) {
            if (args[i]=="--dir") {
                if (i+1>=args.size()) throw std::runtime_error("--dir needs a directory");
                dir=args[i+1]; args.removeAt(i+1); args.removeAt(i);
            } else if (args[i]=="--raw" || args[i]=="export_raw") {
                raw=true; args.removeAt(i);
            } else ++i;
        }
        if (command=="l" && args.size()==1) {
            auto db=cff::read(args[0]);
            out << "INDEX\tTYPE\tNAME\tSUB/VERSION\tBYTES\n";
            for (int i=0;i<db.chunks.size();++i) {
                const auto &c=db.chunks[i];
                out << i << '\t' << c.type << '\t' << cff::name(c.type) << '\t'
                    << c.sub << '/' << c.version << '\t' << c.data.size() << '\n';
            }
        } else if ((command=="u" || command=="p") && args.size()==2) {
            if (dir.isEmpty()) dir=cff::defaultDirectory(args[0]);
            auto sel=cff::selection(args[1]);
            if (command=="u") cff::extract(cff::read(args[0]),dir,sel,raw);
            else {
                cff::Database db;
                if (QFileInfo::exists(args[0])) db=cff::read(args[0]);
                cff::import(db,dir,sel,raw); cff::write(args[0],db);
            }
            out << "Done. Directory " << dir << '\n';
        } else if (command=="d" && (args.size()==2 || args.size()==3)) {
            QString dest=args.size()==3?args[2]:cff::defaultDirectory(args[1])+"/output.cff";
            if (!QDir().mkpath(QFileInfo(dest).absolutePath())) throw std::runtime_error("Cannot create output directory");
            auto delta=cff::difference(cff::read(args[0]),cff::read(args[1]));
            cff::write(dest,delta); out << "Saved " << dest << '\n';
        } else { err << usage(); return 2; }
        return 0;
    } catch (const std::exception &e) { err << "Error: " << e.what() << '\n'; return 1; }
}
}
int main(int argc,char **argv) {
    const QString first=argc>1?QString::fromLocal8Bit(argv[1]):QString();
    const bool command=QStringList{"l","u","p","d","--help","-h","--version"}.contains(first.toLower());
    if (command) {
        QCoreApplication app(argc,argv);
        return cli(app.arguments().mid(1));
    }
    QApplication app(argc,argv);
    app.setApplicationName("SpellForce CFF Tool");
    Window window(first); window.show();
    return app.exec();
}
