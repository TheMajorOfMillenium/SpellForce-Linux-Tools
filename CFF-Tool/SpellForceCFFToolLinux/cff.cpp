#include "cff.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtEndian>
#include <cerrno>
#include <cstring>
#include <iconv.h>
#include <limits>
#include <stdexcept>

namespace cff {
namespace {
[[noreturn]] void fail(const QString &message) {
    throw std::runtime_error(message.toUtf8().constData());
}
quint16 u16(const char *p) { return qFromLittleEndian<quint16>(p); }
quint32 u32(const char *p) { return qFromLittleEndian<quint32>(p); }
void put16(QByteArray &b, quint16 n) {
    char p[2]; qToLittleEndian(n, p); b.append(p, 2);
}
void put32(QByteArray &b, quint32 n) {
    char p[4]; qToLittleEndian(n, p); b.append(p, 4);
}
void saveBytes(const QString &path, const QByteArray &bytes) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
        fail(QString("Cannot write %1: %2").arg(path, f.errorString()));
}
QByteArray loadBytes(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) fail(QString("Cannot open %1: %2").arg(path, f.errorString()));
    return f.readAll();
}
const QMap<int, Schema> &catalog() {
    static const QMap<int, Schema> result = [] {
        QMap<int, Schema> out;
        const auto obj = QJsonDocument::fromJson(loadBytes(":/assets/schemas.json")).object();
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            const auto o = it.value().toObject();
            Schema s;
            s.type = it.key().toInt(); s.version = o["version"].toInt();
            s.size = o["size"].toInt(); s.groupKey = o["groupKey"].toInt();
            s.name = o["name"].toString(); s.group = o["group"].toString();
            s.rowTag = o["rowTag"].toString(); s.childTag = o["childTag"].toString();
            for (const auto &v : o["fields"].toArray()) {
                const auto f = v.toObject();
                Field field;
                field.key = f["key"].toString(); field.offset = f["offset"].toInt();
                field.width = f["width"].toInt(); field.text = f["kind"].toString() == "string";
                field.signedValue = f["signed"].toBool();
                for (const auto &n : f["path"].toArray()) field.path.append(n.toInt());
                s.fields.append(field);
            }
            out.insert(s.type, s);
        }
        return out;
    }();
    return result;
}
QByteArray convert(const QByteArray &input, const char *from, const char *to, bool decoding) {
    iconv_t cd = iconv_open(to, from);
    if (cd == (iconv_t)-1) fail("Character encoding is unavailable");
    QByteArray result;
    char *src = const_cast<char *>(input.constData());
    size_t left = size_t(input.size());
    while (left) {
        char buffer[2048]; char *dst = buffer; size_t room = sizeof(buffer);
        size_t rc = iconv(cd, &src, &left, &dst, &room);
        result.append(buffer, qsizetype(dst-buffer));
        if (rc != size_t(-1)) continue;
        if (errno == E2BIG) continue;
        if (decoding && (errno == EILSEQ || errno == EINVAL) && left) {
            result.append(QString(QChar(uchar(*src))).toUtf8());
            ++src; --left; iconv(cd, nullptr, nullptr, nullptr, nullptr);
            continue;
        }
        iconv_close(cd);
        fail("Text contains a character unavailable in the table's Windows encoding");
    }
    iconv_close(cd);
    return result;
}
const char *encoding(int type, int language) {
    if (type == 2016 && language == 5) return "CP1251";
    if (type == 2016 && language == 6) return "CP1250";
    return "CP1252";
}
quint64 number(const QByteArray &row, int off, int width) {
    if (off < 0 || width < 1 || width > 4 || off + width > row.size()) fail("Invalid field layout");
    quint64 v = 0;
    for (int i=0; i<width; ++i) v |= quint64(uchar(row[off+i])) << (8*i);
    return v;
}
void setNumber(QByteArray &row, const Field &f, const QString &value) {
    bool ok = false;
    qint64 n = value.isEmpty() ? 0 : value.toLongLong(&ok, 10);
    if (!value.isEmpty() && !ok) fail(QString("Invalid number for %1: %2").arg(f.key, value));
    const int bits = f.width*8;
    const qint64 lo = f.signedValue ? -(qint64(1) << (bits-1)) : 0;
    const qint64 hi = f.signedValue ? (qint64(1) << (bits-1))-1 : (qint64(1) << bits)-1;
    if (n < lo || n > hi) fail(QString("%1 is outside its %2 byte range").arg(f.key).arg(f.width));
    for (int i=0; i<f.width; ++i) row[f.offset+i] = char(quint64(n) >> (8*i));
}
struct Node {
    QString tag;
    QMap<QString, QString> attrs;
    QVector<Node> children;
};
void checkAttributes(const Node &n, const QSet<QString> &allowed) {
    for (auto it=n.attrs.cbegin();it!=n.attrs.cend();++it)
        if (!allowed.contains(it.key())) fail("Unexpected attribute "+it.key()+" in "+n.tag);
}
Node readNode(QXmlStreamReader &xml) {
    Node n; n.tag = xml.name().toString();
    for (const auto &a : xml.attributes()) n.attrs.insert(a.name().toString(), a.value().toString());
    while (xml.readNextStartElement()) n.children.append(readNode(xml));
    return n;
}
void writeNode(QXmlStreamWriter &xml, const Node &n) {
    xml.writeStartElement(n.tag);
    for (auto it=n.attrs.cbegin(); it!=n.attrs.cend(); ++it) xml.writeAttribute(it.key(), it.value());
    for (const auto &child : n.children) writeNode(xml, child);
    xml.writeEndElement();
}
Node decodeRow(const Schema &s, const QByteArray &row) {
    Node root; root.tag = s.rowTag;
    int lang = s.type == 2016 ? int(number(row, 2, 1)) : 0;
    if (s.type == 2002) {
        Node abilities; abilities.tag = "RequiredAbilities";
        for (int off : {4,7,10,13}) {
            if (!number(row,off,1) && !number(row,off+1,1) && !number(row,off+2,1)) continue;
            Node a; a.tag = "Ability";
            a.attrs = {{"ID",QString::number(number(row,off,1))},
                       {"Specialisation",QString::number(number(row,off+1,1))},
                       {"Level",QString::number(number(row,off+2,1))}};
            abilities.children.append(a);
        }
        root.children.append(abilities);
        Node data; data.tag = "SpellData";
        for (int off=32; off<72; off+=4) {
            Node d; d.tag="Data"; d.attrs.insert("iValue",QString::number(number(row,off,4)));
            data.children.append(d);
        }
        root.children.append(data);
    } else if (!s.childTag.isEmpty()) {
        if (s.type != 2017 || number(row,3,1) || number(row,4,1) || number(row,5,1)) {
            Node child; child.tag=s.childTag; root.children.append(child);
        }
    }
    for (const auto &f : s.fields) {
        Node *n = &root;
        if (!f.path.isEmpty()) {
            if (s.type == 2002) continue;
            if (root.children.isEmpty()) continue;
            n = &root.children[0];
        }
        QString value;
        if (f.text) {
            QByteArray raw = row.mid(f.offset,f.width);
            int zero = raw.indexOf('\0'); if (zero >= 0) raw.truncate(zero);
            value = QString::fromUtf8(convert(raw,encoding(s.type,lang),"UTF-8",true));
        } else {
            quint64 v=number(row,f.offset,f.width);
            qint64 signedN=qint64(v);
            if (f.signedValue && (v & (quint64(1) << (8*f.width-1))))
                signedN -= qint64(1) << (8*f.width);
            value=QString::number(signedN);
        }
        n->attrs.insert(f.key,value);
    }
    return root;
}
QByteArray encodeRow(const Schema &s, const Node &root) {
    if (root.tag != s.rowTag) fail(QString("Expected %1, found %2").arg(s.rowTag,root.tag));
    QSet<QString> rootKeys, childKeys;
    for (const auto &f : s.fields) {
        if (f.path.isEmpty()) rootKeys.insert(f.key);
        else childKeys.insert(f.key);
    }
    checkAttributes(root,rootKeys);
    if (s.type != 2002) {
        for (const auto &child : root.children) {
            if (s.childTag.isEmpty() || child.tag!=s.childTag || !child.children.isEmpty())
                fail("Unexpected element "+child.tag+" in "+root.tag);
            checkAttributes(child,childKeys);
        }
    }
    QByteArray row(s.size,'\0');
    int lang=0;
    if (s.type == 2016) lang=root.attrs.value("Language").toInt();
    for (const auto &f : s.fields) {
        const Node *n=&root;
        if (!f.path.isEmpty()) {
            if (s.type == 2002) continue;
            if (root.children.isEmpty()) continue;
            n=&root.children[0];
            if (n->tag != s.childTag) fail(QString("Expected %1").arg(s.childTag));
        }
        const QString value=n->attrs.value(f.key);
        if (f.text) {
            const QByteArray raw=convert(value.toUtf8(),"UTF-8",encoding(s.type,lang),false);
            if (raw.size()>f.width) fail(QString("%1 exceeds %2 encoded bytes").arg(f.key).arg(f.width));
            std::memcpy(row.data()+f.offset,raw.constData(),size_t(raw.size()));
        } else setNumber(row,f,value);
    }
    if (s.type == 2002) {
        for (const auto &child : root.children) {
            if (!child.attrs.isEmpty()) fail("Unexpected attributes in "+child.tag);
            if (child.tag == "RequiredAbilities") {
                if (child.children.size()>4) fail("A spell can contain at most four abilities");
                for (int i=0;i<child.children.size();++i) {
                    if (child.children[i].tag!="Ability") fail("Expected Ability");
                    checkAttributes(child.children[i],{"ID","Specialisation","Level"});
                    if (!child.children[i].children.isEmpty()) fail("Unexpected nested ability");
                    int off=4+3*i;
                    for (const QString &key : {QString("ID"),QString("Specialisation"),QString("Level")}) {
                        Field f; f.key=key; f.offset=off++; f.width=1;
                        setNumber(row,f,child.children[i].attrs.value(key));
                    }
                }
            } else if (child.tag == "SpellData") {
                if (child.children.size()>10) fail("A spell can contain at most ten data values");
                for (int i=0;i<child.children.size();++i) {
                    if (child.children[i].tag!="Data") fail("Expected Data");
                    checkAttributes(child.children[i],{"iValue"});
                    if (!child.children[i].children.isEmpty()) fail("Unexpected nested data");
                    Field f; f.key="iValue"; f.offset=32+4*i; f.width=4;
                    setNumber(row,f,child.children[i].attrs.value(f.key));
                }
            } else fail("Unexpected spell element: "+child.tag);
        }
    } else if (root.children.size()>1) fail("Unexpected nested records in "+root.tag);
    return row;
}
QVector<QByteArray> records(const Chunk &c, const Schema &s) {
    QVector<QByteArray> out;
    int off=0, size=int(c.data.size());
    while (off<size) {
        int n=s.size;
        if (c.type==2030 || c.type==2057) {
            if (size-off<5) fail("Truncated outline header");
            n=5+4*uchar(c.data[off+4]);
        }
        if (n<=0 || n>size-off) fail(QString("Invalid record size in %1").arg(s.name));
        out.append(QByteArray::fromRawData(c.data.constData()+off,n));
        off+=n;
    }
    return out;
}
Node decodeOutline(int type, const Schema &s, const QByteArray &r) {
    Node n; n.tag=s.rowTag;
    n.attrs.insert(type==2030?"BuildingID":"ObjectID",QString::number(u16(r.constData())));
    n.attrs.insert("OutlineID",QString::number(uchar(r[2])));
    n.attrs.insert("bCastShadow",QString::number(uchar(r[3])));
    for (int off=5;off<r.size();off+=4) {
        Node p; p.tag="Coords2D";
        p.attrs.insert("X",QString::number(qint16(u16(r.constData()+off))));
        p.attrs.insert("Y",QString::number(qint16(u16(r.constData()+off+2))));
        n.children.append(p);
    }
    return n;
}
QByteArray encodeOutline(int type, const Schema &s, const Node &n) {
    if (n.tag!=s.rowTag || n.children.size()>255) fail("Invalid outline");
    QByteArray b(5,'\0');
    Field f; f.width=2; f.offset=0; f.key=type==2030?"BuildingID":"ObjectID";
    setNumber(b,f,n.attrs.value(f.key));
    f.width=1; f.offset=2; f.key="OutlineID"; setNumber(b,f,n.attrs.value(f.key));
    f.offset=3; f.key="bCastShadow"; setNumber(b,f,n.attrs.value(f.key));
    b[4]=char(n.children.size());
    for (const auto &p : n.children) {
        if (p.tag!="Coords2D") fail("Expected Coords2D");
        QByteArray xy(4,'\0'); f.signedValue=true; f.width=2;
        f.offset=0; f.key="X"; setNumber(xy,f,p.attrs.value("X"));
        f.offset=2; f.key="Y"; setNumber(xy,f,p.attrs.value("Y")); b.append(xy);
    }
    return b;
}
void repairDiffCounts(int type, int width, QByteArray &data) {
    if (type!=2012 && type!=2014 && type!=2026) return;
    for (int first=0;first<data.size();) {
        int end=first+width;
        bool allZero=uchar(data[first+2])==0;
        while (end<data.size() && u16(data.constData()+end)==u16(data.constData()+first)) {
            allZero=allZero && uchar(data[end+2])==0;
            end+=width;
        }
        if (allZero)
            for (int pos=first+width;pos<end;pos+=width) data[pos+2]=char(1);
        first=end;
    }
}
QString stem(int index, int type) {
    return QString("[i%1, t%2] %3").arg(index,3,10,QChar('0')).arg(type).arg(name(type));
}
Chunk readXml(const QString &file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) fail("Cannot open "+file);
    QXmlStreamReader xml(&f);
    if (!xml.readNextStartElement() || xml.name()!="XMLChunk") fail("Missing XMLChunk in "+file);
    const auto attrs=xml.attributes();
    auto attrNum=[&](const QString &key) {
        bool ok=false; int n=attrs.value(key).toInt(&ok);
        if (!ok || n<0 || n>65535) fail("Invalid XMLChunk "+key);
        return quint16(n);
    };
    Chunk c; c.type=attrNum("Type"); c.sub=attrNum("SubType");
    c.flags=attrNum("Flags"); c.version=attrNum("Version");
    const Schema *s=schema(c.type);
    if (!s || s->version!=c.version || c.sub!=0) fail(QString("Unsupported XML table %1 subtype %2 version %3").arg(c.type).arg(c.sub).arg(c.version));
    if (!xml.readNextStartElement() || xml.name()!=s->group) fail("Wrong table element in "+file);
    while (xml.readNextStartElement()) {
        Node row=readNode(xml);
        c.data.append(s->size ? encodeRow(*s,row) : encodeOutline(c.type,*s,row));
    }
    while (!xml.atEnd()) xml.readNext();
    if (xml.hasError()) fail(QString("%1: %2").arg(file,xml.errorString()));
    return c;
}
}

const Schema *schema(int type) {
    const auto &c=catalog(); auto it=c.constFind(type);
    return it==c.cend() ? nullptr : &it.value();
}
QString name(int type) {
    const auto *s=schema(type); return s ? s->name : QString("Type%1").arg(type);
}
Selection selection(const QString &arg) {
    if (arg.compare("a",Qt::CaseInsensitive)==0) return {};
    if (arg.size()<2 || !QString("itn").contains(arg[0].toLower())) fail("Use a, iN, tN or nName");
    Selection s; s.mode=arg[0].toLower(); s.value=arg.mid(1);
    if (s.mode!='n') {
        bool ok=false; s.value.toInt(&ok,0);
        if (!ok) fail("Invalid numeric selector: "+arg);
    }
    return s;
}
bool Selection::matches(int index,int type) const {
    if (mode=='a') return true;
    if (mode=='n') return name(type).compare(value,Qt::CaseInsensitive)==0;
    bool ok=false; int n=value.toInt(&ok,0);
    return ok && (mode=='i'?index:type)==n;
}
QString defaultDirectory(const QString &file) { return file+".data"; }
Database read(const QString &file) {
    QByteArray b=loadBytes(file);
    if (b.size()<20 || b.left(4)!=QByteArray::fromHex("12dd72dd")) fail("Not a SpellForce CFF file: "+file);
    Database db; db.header=b.left(20);
    qsizetype pos=20;
    while (pos<b.size()) {
        if (b.size()-pos<12) fail("Truncated CFF chunk header");
        const char *p=b.constData()+pos;
        Chunk c; c.type=u16(p); c.sub=u16(p+2); c.flags=u16(p+4);
        quint32 size=u32(p+6); c.version=u16(p+10); pos+=12;
        if (quint64(size)>quint64(b.size()-pos)) fail("Truncated CFF chunk data");
        c.data=b.mid(pos,size); db.chunks.append(c); pos+=size;
    }
    return db;
}
void write(const QString &file,const Database &db) {
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly)) fail("Cannot write "+file+": "+f.errorString());
    auto add=[&](const QByteArray &b) { if (f.write(b)!=b.size()) fail("Write failed: "+file); };
    add(db.header);
    for (const auto &c : db.chunks) {
        if (quint64(c.data.size())>std::numeric_limits<quint32>::max()) fail("Chunk exceeds 4 GiB");
        QByteArray h; put16(h,c.type); put16(h,c.sub); put16(h,c.flags);
        put32(h,quint32(c.data.size())); put16(h,c.version); add(h); add(c.data);
    }
    if (!f.commit()) fail("Cannot finish "+file+": "+f.errorString());
}
void extract(const Database &db,const QString &dir,Selection sel,bool raw) {
    if (!QDir().mkpath(dir)) fail("Cannot create "+dir);
    if (!raw && !QFile::exists(QDir(dir).filePath("SFCFF.dtd")))
        saveBytes(QDir(dir).filePath("SFCFF.dtd"),loadBytes(":/assets/SFCFF.dtd"));
    QJsonArray manifest;
    int count=0;
    for (int i=0;i<db.chunks.size();++i) {
        const auto &c=db.chunks[i]; if (!sel.matches(i,c.type)) continue;
        ++count;
        const QString path=QDir(dir).filePath(stem(i,c.type)+(raw?".bin":".xml"));
        if (raw) saveBytes(path,c.data);
        else {
            const auto *s=schema(c.type);
            if (!s || s->version!=c.version || c.sub!=0) fail(QString("Unsupported table %1 subtype %2 version %3. Extract raw instead.").arg(c.type).arg(c.sub).arg(c.version));
            QSaveFile f(path);
            if (!f.open(QIODevice::WriteOnly)) fail("Cannot write "+path);
            QXmlStreamWriter xml(&f); xml.setAutoFormatting(true);
            xml.writeStartDocument(); xml.writeDTD("<!DOCTYPE XMLChunk SYSTEM \"SFCFF.dtd\">");
            xml.writeStartElement("XMLChunk");
            xml.writeAttribute("Type",QString::number(c.type)); xml.writeAttribute("SubType",QString::number(c.sub));
            xml.writeAttribute("Flags",QString::number(c.flags)); xml.writeAttribute("Version",QString::number(c.version));
            xml.writeStartElement(s->group);
            for (const auto &row : records(c,*s))
                writeNode(xml,s->size ? decodeRow(*s,row) : decodeOutline(c.type,*s,row));
            xml.writeEndElement(); xml.writeEndElement(); xml.writeEndDocument();
            if (xml.hasError() || !f.commit()) fail("Cannot finish "+path);
        }
        QJsonObject entry{{"index",i},{"type",int(c.type)},{"sub",int(c.sub)},
                          {"flags",int(c.flags)},{"version",int(c.version)}};
        manifest.append(entry);
    }
    if (!count) fail("No chunks matched the selection");
    if (raw) {
        QJsonObject m{{"header",QString::fromLatin1(db.header.toBase64())},{"chunks",manifest}};
        saveBytes(QDir(dir).filePath("cff-manifest.json"),QJsonDocument(m).toJson());
    }
}
void import(Database &db,const QString &dir,Selection sel,bool raw) {
    QDir d(dir);
    if (!d.exists()) fail("Directory does not exist: "+dir);
    QJsonObject manifest;
    const QString mf=d.filePath("cff-manifest.json");
    if (raw && QFile::exists(mf)) manifest=QJsonDocument::fromJson(loadBytes(mf)).object();
    QMap<int,QJsonObject> headers;
    for (const auto &v : manifest["chunks"].toArray()) {
        auto o=v.toObject(); headers.insert(o["index"].toInt(),o);
    }
    if (db.chunks.isEmpty() && raw && manifest.contains("header")) {
        QByteArray h=QByteArray::fromBase64(manifest["header"].toString().toLatin1());
        if (h.size()==20 && h.left(4)==QByteArray::fromHex("12dd72dd")) db.header=h;
    }
    static const QRegularExpression pattern("^\\[i(\\d+), t(\\d+)\\] .*\\.(xml|bin)$",QRegularExpression::CaseInsensitiveOption);
    QMap<int,QString> files;
    QMap<int,int> types;
    for (const auto &file : d.entryList({raw?"*.bin":"*.xml"},QDir::Files,QDir::Name)) {
        auto m=pattern.match(file); if (!m.hasMatch()) continue;
        int i=m.captured(1).toInt(), t=m.captured(2).toInt();
        if (t>65535 || files.contains(i)) fail("Invalid or duplicate chunk filename: "+file);
        files.insert(i,d.filePath(file)); types.insert(i,t);
    }
    int count=0;
    for (auto it=files.cbegin();it!=files.cend();++it) {
        int i=it.key(), t=types[i]; if (!sel.matches(i,t)) continue;
        Chunk c;
        if (raw) {
            const auto h=headers.value(i);
            const auto *s=schema(t);
            if (h.isEmpty() && !s) fail("Raw chunk needs a manifest: "+it.value());
            c.type=quint16(t); c.sub=quint16(h["sub"].toInt()); c.flags=quint16(h["flags"].toInt());
            c.version=quint16(h.isEmpty()?s->version:h["version"].toInt()); c.data=loadBytes(it.value());
        } else {
            c=readXml(it.value());
            if (c.type!=t) fail("Filename and XML type disagree: "+it.value());
        }
        int target=-1;
        if (i<db.chunks.size() && db.chunks[i].type==c.type && db.chunks[i].sub==c.sub) target=i;
        else for (int j=0;j<db.chunks.size();++j)
            if (db.chunks[j].type==c.type && db.chunks[j].sub==c.sub) { target=j; break; }
        if (target<0) db.chunks.append(c); else db.chunks[target]=c;
        ++count;
    }
    if (!count) fail("No matching chunk files in "+dir);
}
Database difference(const Database &base,const Database &modified) {
    Database out; out.header=modified.header;
    qToLittleEndian(quint32(0xdeaddead),out.header.data()+16);
    for (const auto &c : modified.chunks) {
        const Chunk *old=nullptr;
        for (const auto &b : base.chunks)
            if (b.type==c.type && b.sub==c.sub && b.version==c.version) { old=&b; break; }
        if (!old) { out.chunks.append(c); continue; }
        if (old->data==c.data) continue;
        const auto *s=schema(c.type);
        if (!s || s->version!=c.version || c.sub!=0) { out.chunks.append(c); continue; }
        const auto a=records(*old,*s), b=records(c,*s);
        QByteArray data;
        if (s->groupKey) {
            QHash<QByteArray,QByteArray> ag,bg;
            for (const auto &r : a) ag[r.left(s->groupKey)].append(r);
            for (const auto &r : b) bg[r.left(s->groupKey)].append(r);
            for (const auto &r : b) {
                const auto key=r.left(s->groupKey);
                if (ag.value(key)!=bg.value(key)) data.append(r);
            }
        } else {
            QSet<QByteArray> existing;
            for (const auto &r : a) existing.insert(r);
            for (const auto &r : b) if (!existing.contains(r)) data.append(r);
        }
        if (!data.isEmpty()) {
            repairDiffCounts(c.type,s->size,data);
            Chunk n=c; n.data=std::move(data); out.chunks.append(n);
        }
    }
    return out;
}
}
