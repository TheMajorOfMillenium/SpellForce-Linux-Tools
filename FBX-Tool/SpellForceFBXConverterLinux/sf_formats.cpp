#include "sf_formats.h"

#include <QDataStream>
#include <QFile>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <cmath>

namespace sf {
namespace {

constexpr quint32 kMaxRecords = 8'000'000;

void setup(QDataStream &stream)
{
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
}

bool openInput(const QString &path, QFile *file, QDataStream *stream, QString *error)
{
    file->setFileName(path);
    if (!file->open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1: %2").arg(path, file->errorString());
        return false;
    }
    stream->setDevice(file);
    setup(*stream);
    return true;
}

bool openOutput(const QString &path, QFile *file, QDataStream *stream, QString *error)
{
    file->setFileName(path);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(path, file->errorString());
        return false;
    }
    stream->setDevice(file);
    setup(*stream);
    return true;
}

bool checkedCount(quint32 value, const QString &what, QString *error)
{
    if (value <= kMaxRecords) return true;
    if (error) *error = QStringLiteral("Unreasonable %1 count (%2)").arg(what).arg(value);
    return false;
}

bool readMap(QDataStream &in, TextureMap *map)
{
    quint8 renderMode = 0, alpha = 0, flags = 0, depthBias = 0;
    in >> map->textureId >> map->unknown >> map->uvMode >> map->reserved
       >> renderMode >> alpha >> flags >> depthBias >> map->tiling;
    map->renderMode = renderMode;
    map->alpha = alpha;
    map->flags = flags;
    map->depthBias = depthBias;
    char name[64]{};
    if (in.readRawData(name, sizeof(name)) != int(sizeof(name))) return false;
    int length = 0;
    while (length < int(sizeof(name)) && name[length] != '\0') ++length;
    map->name = QString::fromUtf8(name, length);
    return in.status() == QDataStream::Ok;
}

void writeMap(QDataStream &out, const TextureMap &map)
{
    out << map.textureId << map.unknown << map.uvMode << map.reserved
        << map.renderMode << map.alpha << map.flags << map.depthBias << map.tiling;
    QByteArray name = map.name.toUtf8();
    name.truncate(63);
    name.resize(64);
    out.writeRawData(name.constData(), 64);
}

QString property(const QString &block, const QString &key)
{
    const QRegularExpression re(QStringLiteral("(?:^|\\n)\\s*%1\\s*=\\s*([^\\r\\n]+)")
                                .arg(QRegularExpression::escape(key)));
    const auto match = re.match(block);
    if (!match.hasMatch()) return {};
    return match.captured(1).trimmed();
}

float firstFloat(const QString &value, float fallback = 0.0f)
{
    const QRegularExpression re(QStringLiteral("[-+]?(?:[0-9]*\\.)?[0-9]+(?:[eE][-+]?[0-9]+)?"));
    const auto match = re.match(value);
    if (!match.hasMatch()) return fallback;
    bool ok = false;
    const float result = match.captured(0).toFloat(&ok);
    return ok ? result : fallback;
}

QVector<float> floatsIn(const QString &value)
{
    QVector<float> values;
    static const QRegularExpression re(QStringLiteral("[-+]?(?:[0-9]*\\.)?[0-9]+(?:[eE][-+]?[0-9]+)?"));
    auto it = re.globalMatch(value);
    while (it.hasNext()) values.append(it.next().captured(0).toFloat());
    return values;
}

QVector<QPair<int, QString>> boneBlocks(const QString &text)
{
    QVector<QPair<int, QString>> result;
    static const QRegularExpression header(QStringLiteral("\\[B(\\d+)\\]\\s*\\{"));
    auto it = header.globalMatch(text);
    QVector<QRegularExpressionMatch> matches;
    while (it.hasNext()) matches.append(it.next());
    for (qsizetype i = 0; i < matches.size(); ++i) {
        const auto &match = matches[i];
        const qsizetype start = match.capturedEnd() - 1;
        int depth = 0;
        qsizetype end = start;
        for (; end < text.size(); ++end) {
            if (text[end] == '{') ++depth;
            if (text[end] == '}' && --depth == 0) { ++end; break; }
        }
        if (depth != 0) continue;
        result.append(qMakePair(match.captured(1).toInt(), text.mid(start, end - start)));
    }
    return result;
}

} // namespace

bool readMsb(const QString &path, Mesh *mesh, QString *error)
{
    if (!mesh) return false;
    QFile file;
    QDataStream in;
    if (!openInput(path, &file, &in, error)) return false;

    quint8 a = 0, b = 0, c = 0, d = 0;
    quint16 bufferCount = 0;
    in >> a >> b >> bufferCount >> c >> d;
    if (in.status() != QDataStream::Ok || bufferCount == 0 || !checkedCount(bufferCount, QStringLiteral("mesh buffer"), error)) {
        if (error && error->isEmpty()) *error = QStringLiteral("Invalid MSB header in %1").arg(path);
        return false;
    }

    Mesh parsed;
    parsed.buffers.reserve(bufferCount);
    for (quint16 part = 0; part < bufferCount; ++part) {
        MeshBuffer buffer;
        quint8 partA = 0, partB = 0;
        quint16 vertexCount = 0, reservedA = 0, faceCount = 0, reservedB = 0;
        in >> partA >> partB >> vertexCount >> reservedA >> faceCount >> reservedB;
        if (in.status() != QDataStream::Ok || !checkedCount(vertexCount, QStringLiteral("vertex"), error) || !checkedCount(faceCount, QStringLiteral("face"), error)) {
            if (error && error->isEmpty()) *error = QStringLiteral("Truncated or invalid MSB buffer header");
            return false;
        }
        buffer.vertices.reserve(vertexCount);
        for (quint32 i = 0; i < vertexCount; ++i) {
            Vertex v;
            in >> v.position.x >> v.position.y >> v.position.z
               >> v.normal.x >> v.normal.y >> v.normal.z
               >> v.color[0] >> v.color[1] >> v.color[2] >> v.color[3]
               >> v.uv.x >> v.uv.y >> v.id;
            if (in.status() != QDataStream::Ok) {
                if (error) *error = QStringLiteral("Truncated vertex data in %1").arg(path);
                return false;
            }
            buffer.vertices.append(v);
        }
        buffer.triangles.reserve(faceCount);
        for (quint32 i = 0; i < faceCount; ++i) {
            Triangle t;
            in >> t.a >> t.b >> t.c >> t.material;
            if (in.status() != QDataStream::Ok || t.a >= vertexCount || t.b >= vertexCount || t.c >= vertexCount) {
                if (error) *error = QStringLiteral("Invalid triangle index in %1").arg(path);
                return false;
            }
            buffer.triangles.append(t);
        }
        quint8 materialA = 0, materialB = 0;
        in >> materialA >> materialB;
        if (!readMap(in, &buffer.material.mainTexture) || !readMap(in, &buffer.material.secondaryTexture)) {
            if (error) *error = QStringLiteral("Truncated material data in %1").arg(path);
            return false;
        }
        for (quint8 &value : buffer.material.diffuse) in >> value;
        for (quint8 &value : buffer.material.emission) in >> value;
        for (quint8 &value : buffer.material.specular) in >> value;
        in >> buffer.boundsMin.x >> buffer.boundsMin.y >> buffer.boundsMin.z
           >> buffer.boundsMax.x >> buffer.boundsMax.y >> buffer.boundsMax.z
           >> buffer.reserved[0] >> buffer.reserved[1];
        if (in.status() != QDataStream::Ok) {
            if (error) *error = QStringLiteral("Truncated material or bounds data in %1").arg(path);
            return false;
        }
        parsed.buffers.append(std::move(buffer));
    }
    in >> parsed.boundsMin.x >> parsed.boundsMin.y >> parsed.boundsMin.z
       >> parsed.boundsMax.x >> parsed.boundsMax.y >> parsed.boundsMax.z;
    if (in.status() != QDataStream::Ok) {
        if (error) *error = QStringLiteral("Missing model bounds in %1").arg(path);
        return false;
    }
    *mesh = std::move(parsed);
    return true;
}

bool writeMsb(const QString &path, const Mesh &mesh, QString *error)
{
    if (mesh.buffers.isEmpty() || mesh.buffers.size() > 65535) {
        if (error) *error = QStringLiteral("MSB needs between 1 and 65535 material buffers");
        return false;
    }
    QFile file;
    QDataStream out;
    if (!openOutput(path, &file, &out, error)) return false;
    out << quint8(0) << quint8(2) << quint16(mesh.buffers.size()) << quint8(0) << quint8(0);
    for (const MeshBuffer &buffer : mesh.buffers) {
        if (buffer.vertices.size() > 65535 || buffer.triangles.size() > 65535) {
            if (error) *error = QStringLiteral("An MSB material buffer exceeds the 16-bit vertex or face limit");
            return false;
        }
        out << quint8(0) << quint8(2) << quint16(buffer.vertices.size()) << quint16(0)
            << quint16(buffer.triangles.size()) << quint16(0);
        for (const Vertex &v : buffer.vertices) {
            out << v.position.x << v.position.y << v.position.z
                << v.normal.x << v.normal.y << v.normal.z
                << v.color[0] << v.color[1] << v.color[2] << v.color[3]
                << v.uv.x << v.uv.y << v.id;
        }
        for (const Triangle &t : buffer.triangles) out << t.a << t.b << t.c << t.material;
        out << quint8(0) << quint8(2);
        writeMap(out, buffer.material.mainTexture);
        writeMap(out, buffer.material.secondaryTexture);
        for (quint8 value : buffer.material.diffuse) out << value;
        for (quint8 value : buffer.material.emission) out << value;
        for (quint8 value : buffer.material.specular) out << value;
        out << buffer.boundsMin.x << buffer.boundsMin.y << buffer.boundsMin.z
            << buffer.boundsMax.x << buffer.boundsMax.y << buffer.boundsMax.z
            << buffer.reserved[0] << buffer.reserved[1];
    }
    out << mesh.boundsMin.x << mesh.boundsMin.y << mesh.boundsMin.z
        << mesh.boundsMax.x << mesh.boundsMax.y << mesh.boundsMax.z;
    if (out.status() != QDataStream::Ok) {
        if (error) *error = QStringLiteral("Failed while writing %1").arg(path);
        return false;
    }
    return true;
}

bool readBor(const QString &path, Skeleton *skeleton, QString *error)
{
    if (!skeleton) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1: %2").arg(path, file.errorString());
        return false;
    }
    const QString text = QString::fromUtf8(file.readAll());
    const QVector<QPair<int, QString>> blocks = boneBlocks(text);
    if (blocks.isEmpty() || blocks.size() > 65535) {
        if (error) *error = QStringLiteral("No valid bone records found in %1").arg(path);
        return false;
    }
    Skeleton parsed;
    parsed.bones.resize(blocks.size());
    for (const auto &item : blocks) {
        Bone bone;
        const QString block = item.second;
        const QString idText = property(block, QStringLiteral("Id"));
        const QString parentText = property(block, QStringLiteral("F"));
        bone.id = idText.toUInt();
        bone.parent = parentText.toInt();
        QString name = property(block, QStringLiteral("N"));
        if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
        bone.name = name;
        const QVector<float> pos = floatsIn(property(block, QStringLiteral("P")));
        const QVector<float> rim = floatsIn(property(block, QStringLiteral("Rim")));
        bone.position = {pos.value(0), pos.value(1), pos.value(2)};
        bone.rotation.w = firstFloat(property(block, QStringLiteral("Rre")), 1.0f);
        bone.rotation.x = rim.value(0);
        bone.rotation.y = rim.value(1);
        bone.rotation.z = rim.value(2);
        static const QRegularExpression weightRe(
            QStringLiteral("\\[V\\d+\\]\\s*\\{([^}]*)\\}"),
            QRegularExpression::DotMatchesEverythingOption);
        auto weightIt = weightRe.globalMatch(block);
        while (weightIt.hasNext()) {
            const QString weightBlock = weightIt.next().captured(1);
            Weight weight;
            weight.vertex = property(weightBlock, QStringLiteral("I")).toUInt();
            const QVector<float> weightPos = floatsIn(property(weightBlock, QStringLiteral("P")));
            weight.position = {weightPos.value(0), weightPos.value(1), weightPos.value(2)};
            weight.value = firstFloat(property(weightBlock, QStringLiteral("W")));
            bone.weights.append(weight);
        }
        if (bone.id >= quint32(parsed.bones.size())) {
            if (error) *error = QStringLiteral("Bone IDs are not contiguous in %1").arg(path);
            return false;
        }
        parsed.bones[int(bone.id)] = std::move(bone);
    }
    *skeleton = std::move(parsed);
    return true;
}

bool writeBor(const QString &path, const Skeleton &skeleton, QString *error)
{
    if (skeleton.bones.isEmpty() || skeleton.bones.size() > 65535) {
        if (error) *error = QStringLiteral("BOR needs between 1 and 65535 bones");
        return false;
    }
    QString text;
    QTextStream out(&text);
    out.setRealNumberNotation(QTextStream::FixedNotation);
    out.setRealNumberPrecision(9);
    out << "// DES file 'SpellForce FBX Tool export'.\n// Do not modify.\n\n[AnimData]\n{\n"
        << "\tNOB = " << skeleton.bones.size() << "\n\tNOSV = 1\n";
    for (qsizetype i = 0; i < skeleton.bones.size(); ++i) {
        const Bone &bone = skeleton.bones[i];
        QString escaped = bone.name;
        escaped.replace('"', "\\\"");
        out << "\n\t[B" << i << "]\n\t{\n"
            << "\t\tN = \"" << escaped << "\"\n"
            << "\t\tId = " << i << "\n"
            << "\t\tF = " << bone.parent << "\n"
            << "\t\t[SV0]\n\t\t{\n"
            << "\t\t\tT = 0.000000\n"
            << "\t\t\tP = " << bone.position.x << ", " << bone.position.y << ", " << bone.position.z << "\n"
            << "\t\t\tRre = " << bone.rotation.w << "\n"
            << "\t\t\tRim = " << bone.rotation.x << ", " << bone.rotation.y << ", " << bone.rotation.z << "\n";
        for (const Weight &weight : bone.weights) {
            out << "\t\t\t[V0]\n\t\t\t{\n"
                << "\t\t\t\tI = " << weight.vertex << "\n"
                << "\t\t\t\tP = " << weight.position.x << ", " << weight.position.y << ", " << weight.position.z << "\n"
                << "\t\t\t\tW = " << weight.value << "\n"
                << "\t\t\t}\n";
        }
        out << "\t\t}\n\t}\n";
    }
    out << "}\n";
    QByteArray bytes = text.toUtf8();
    bytes.replace("\n", "\r\n");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size()) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

bool readBob(const QString &path, Animation *animation, QString *error)
{
    if (!animation) return false;
    QFile file;
    QDataStream in;
    if (!openInput(path, &file, &in, error)) return false;
    Animation parsed;
    quint32 boneCount = 0;
    in >> parsed.version >> boneCount;
    if (in.status() != QDataStream::Ok || boneCount == 0 || !checkedCount(boneCount, QStringLiteral("animation track"), error)) {
        if (error && error->isEmpty()) *error = QStringLiteral("Invalid BOB header in %1").arg(path);
        return false;
    }
    parsed.tracks.reserve(boneCount);
    for (quint32 i = 0; i < boneCount; ++i) {
        AnimationTrack track;
        quint32 ignored = 0, keyCount = 0;
        in >> ignored >> track.rotationWeight >> track.rotationDuration >> track.rotationMode >> keyCount;
        if (in.status() != QDataStream::Ok || !checkedCount(keyCount, QStringLiteral("rotation key"), error)) {
            if (error && error->isEmpty()) *error = QStringLiteral("Invalid rotation track in %1").arg(path);
            return false;
        }
        track.rotations.reserve(keyCount);
        for (quint32 k = 0; k < keyCount; ++k) {
            RotationKey key;
            in >> key.value.w >> key.value.x >> key.value.y >> key.value.z >> key.time;
            track.rotations.append(key);
        }
        in >> ignored >> track.positionWeight >> track.positionDuration >> track.positionMode >> keyCount;
        if (in.status() != QDataStream::Ok || !checkedCount(keyCount, QStringLiteral("position key"), error)) {
            if (error && error->isEmpty()) *error = QStringLiteral("Invalid position track in %1").arg(path);
            return false;
        }
        track.positions.reserve(keyCount);
        for (quint32 k = 0; k < keyCount; ++k) {
            PositionKey key;
            in >> key.value.x >> key.value.y >> key.value.z >> key.time;
            track.positions.append(key);
        }
        if (in.status() != QDataStream::Ok) {
            if (error) *error = QStringLiteral("Truncated animation keys in %1").arg(path);
            return false;
        }
        parsed.tracks.append(std::move(track));
    }
    *animation = std::move(parsed);
    return true;
}

bool writeBob(const QString &path, const Animation &animation, QString *error)
{
    if (animation.tracks.isEmpty() || animation.tracks.size() > int(kMaxRecords)) {
        if (error) *error = QStringLiteral("BOB needs at least one animation track");
        return false;
    }
    QFile file;
    QDataStream out;
    if (!openOutput(path, &file, &out, error)) return false;
    out << animation.version << quint32(animation.tracks.size());
    for (const AnimationTrack &track : animation.tracks) {
        out << quint32(0) << track.rotationWeight << track.rotationDuration << track.rotationMode
            << quint32(track.rotations.size());
        for (const RotationKey &key : track.rotations)
            out << key.value.w << key.value.x << key.value.y << key.value.z << key.time;
        out << quint32(0) << track.positionWeight << track.positionDuration << track.positionMode
            << quint32(track.positions.size());
        for (const PositionKey &key : track.positions)
            out << key.value.x << key.value.y << key.value.z << key.time;
    }
    if (out.status() != QDataStream::Ok) {
        if (error) *error = QStringLiteral("Failed while writing %1").arg(path);
        return false;
    }
    return true;
}

} // namespace sf
