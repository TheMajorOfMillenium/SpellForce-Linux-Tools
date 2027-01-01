#pragma once

#include <QByteArray>
#include <QVector>
#include <QString>

namespace cff {
struct Field {
    QString key;
    QVector<int> path;
    int offset = 0, width = 0;
    bool text = false, signedValue = false;
};
struct Schema {
    int type = 0, version = 0, size = 0, groupKey = 0;
    QString name, group, rowTag, childTag;
    QVector<Field> fields;
};
struct Chunk {
    quint16 type = 0, sub = 0, flags = 0, version = 0;
    QByteArray data;
};
struct Database {
    QByteArray header = QByteArray::fromHex("12dd72dd02000000020000000100000000000000");
    QVector<Chunk> chunks;
};
struct Selection {
    QChar mode = 'a';
    QString value;
    bool matches(int index, int type) const;
};
const Schema *schema(int type);
QString name(int type);
Selection selection(const QString &arg);
Database read(const QString &file);
void write(const QString &file, const Database &db);
void extract(const Database &db, const QString &dir, Selection sel, bool raw);
void import(Database &db, const QString &dir, Selection sel, bool raw);
Database difference(const Database &base, const Database &modified);
QString defaultDirectory(const QString &file);
}
