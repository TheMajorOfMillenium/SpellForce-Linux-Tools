#include "converter.h"

#include "fbx_bridge.h"
#include "sf_formats.h"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace sf {
namespace {

struct Influence { int bone = -1; float weight = 0.0f; };
struct SkinVertex { Vertex vertex; QVector<Influence> influences; };
struct SkinBatch {
    quint32 material = 0;
    Material sourceMaterial;
    QVector<quint32> bones;
    QVector<SkinVertex> vertices;
    QVector<Triangle> triangles;
    Vec3 boundsMin;
    Vec3 boundsMax;
};

void setupStream(QDataStream &stream)
{
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
}

QString basePath(const QString &path)
{
    QFileInfo info(path);
    return info.dir().filePath(info.completeBaseName());
}

QString stem(const QString &path)
{
    return QFileInfo(path).completeBaseName().toCaseFolded();
}

bool writeSkinFiles(const QString &base, const Mesh &mesh, const Skeleton &skeleton, QString *error)
{
    if (skeleton.bones.isEmpty()) {
        if (error) *error = QStringLiteral("Cannot write skin files without a skeleton");
        return false;
    }
    QMap<quint32, QVector<Influence>> weightsByVertex;
    for (qsizetype bi = 0; bi < skeleton.bones.size(); ++bi) {
        for (const Weight &weight : skeleton.bones[bi].weights) {
            if (weight.value > 0.0f) weightsByVertex[weight.vertex].append({int(bi), weight.value});
        }
    }
    for (auto it = weightsByVertex.begin(); it != weightsByVertex.end(); ++it) {
        std::sort(it.value().begin(), it.value().end(), [](const Influence &a, const Influence &b) { return a.weight > b.weight; });
        if (it.value().size() > 3) it.value().resize(3);
        float total = 0.0f;
        for (const Influence &inf : it.value()) total += inf.weight;
        if (total > 0.0f) for (Influence &inf : it.value()) inf.weight /= total;
    }

    QVector<SkinBatch> batches;
    for (qsizetype materialIndex = 0; materialIndex < mesh.buffers.size(); ++materialIndex) {
        const MeshBuffer &source = mesh.buffers[materialIndex];
        SkinBatch current;
        current.material = quint32(materialIndex);
        current.sourceMaterial = source.material;
        bool haveBatch = false;
        auto flush = [&]() {
            if (haveBatch && !current.triangles.isEmpty()) batches.append(current);
            current = SkinBatch{};
            current.material = quint32(materialIndex);
            current.sourceMaterial = source.material;
            haveBatch = false;
        };
        for (const Triangle &triangle : source.triangles) {
            const quint16 localIndices[3] = {triangle.a, triangle.b, triangle.c};
            QVector<Influence> perCorner[3];
            QSet<int> neededBones;
            for (int corner = 0; corner < 3; ++corner) {
                const Vertex &vertex = source.vertices[localIndices[corner]];
                perCorner[corner] = weightsByVertex.value(vertex.id);
                if (perCorner[corner].isEmpty()) perCorner[corner].append({0, 1.0f});
                for (const Influence &inf : perCorner[corner]) neededBones.insert(inf.bone);
            }
            QSet<int> existing;
            for (quint32 bone : current.bones) existing.insert(int(bone));
            QSet<int> combined = existing;
            combined.unite(neededBones);
            if (haveBatch && (combined.size() > 20 || current.vertices.size() + 3 > 65535)) flush();
            if (!haveBatch) {
                haveBatch = true;
                QVector<int> sortedBones = neededBones.values().toVector();
                std::sort(sortedBones.begin(), sortedBones.end());
                for (int bone : sortedBones) current.bones.append(quint32(bone));
            } else {
                QVector<int> sortedBones = neededBones.values().toVector();
                std::sort(sortedBones.begin(), sortedBones.end());
                for (int bone : sortedBones) if (!current.bones.contains(quint32(bone))) current.bones.append(quint32(bone));
            }
            Triangle outTriangle;
            outTriangle.material = quint16(materialIndex);
            for (int corner = 0; corner < 3; ++corner) {
                SkinVertex outVertex;
                outVertex.vertex = source.vertices[localIndices[corner]];
                outVertex.influences = perCorner[corner];
                const quint16 newIndex = quint16(current.vertices.size());
                if (corner == 0) outTriangle.a = newIndex;
                if (corner == 1) outTriangle.b = newIndex;
                if (corner == 2) outTriangle.c = newIndex;
                current.vertices.append(outVertex);
            }
            current.triangles.append(outTriangle);
        }
        flush();
    }
    if (batches.isEmpty()) {
        if (error) *error = QStringLiteral("No triangles were available for the skin data");
        return false;
    }

    QFile skinFile(base + QStringLiteral(".msb2"));
    if (!skinFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(skinFile.fileName(), skinFile.errorString());
        return false;
    }
    QDataStream out(&skinFile);
    setupStream(out);
    out << quint8(0) << quint8(2) << quint16(batches.size()) << quint8(0) << quint8(0);
    Vec3 globalMin{}, globalMax{};
    bool firstGlobal = true;
    for (SkinBatch &batch : batches) {
        out << quint8(0) << quint8(2) << quint16(batch.vertices.size()) << quint16(0)
            << quint16(batch.triangles.size()) << quint16(0);
        bool first = true;
        for (const SkinVertex &vertex : batch.vertices) {
            const Vec3 &p = vertex.vertex.position;
            const Vec3 &n = vertex.vertex.normal;
            if (first) { batch.boundsMin = batch.boundsMax = p; first = false; }
            else {
                batch.boundsMin.x = std::min(batch.boundsMin.x, p.x); batch.boundsMin.y = std::min(batch.boundsMin.y, p.y); batch.boundsMin.z = std::min(batch.boundsMin.z, p.z);
                batch.boundsMax.x = std::max(batch.boundsMax.x, p.x); batch.boundsMax.y = std::max(batch.boundsMax.y, p.y); batch.boundsMax.z = std::max(batch.boundsMax.z, p.z);
            }
            if (firstGlobal) { globalMin = globalMax = p; firstGlobal = false; }
            else {
                globalMin.x = std::min(globalMin.x, p.x); globalMin.y = std::min(globalMin.y, p.y); globalMin.z = std::min(globalMin.z, p.z);
                globalMax.x = std::max(globalMax.x, p.x); globalMax.y = std::max(globalMax.y, p.y); globalMax.z = std::max(globalMax.z, p.z);
            }
            float normalized[3] = {0, 0, 0};
            quint8 boneIndex[3] = {0, 0, 0};
            for (int i = 0; i < vertex.influences.size() && i < 3; ++i) {
                const Influence &influence = vertex.influences[i];
                normalized[i] = influence.weight;
                const int local = batch.bones.indexOf(quint32(influence.bone));
                boneIndex[i] = quint8(std::max(0, local));
            }
            const auto quantize = [](float weight) { return quint8(std::clamp(int(std::lround(weight * 255.0f)), 0, 255)); };
            out << p.x << p.y << p.z << n.x << n.y << n.z
                << quantize(normalized[2]) << quantize(normalized[1]) << quantize(normalized[0]) << quint8(0)
                << vertex.vertex.uv.x << vertex.vertex.uv.y
                << boneIndex[2] << boneIndex[1] << boneIndex[0] << quint8(0);
        }
        for (const Triangle &triangle : batch.triangles) out << triangle.a << triangle.b << triangle.c << triangle.material;
        out << quint8(0) << quint8(2);
        const auto writeMap = [&](const TextureMap &map) {
            out << map.textureId << map.unknown << map.uvMode << map.reserved
                << map.renderMode << map.alpha << map.flags << map.depthBias << map.tiling;
            QByteArray name = map.name.toUtf8(); name.truncate(63); name.resize(64); out.writeRawData(name.constData(), 64);
        };
        writeMap(batch.sourceMaterial.mainTexture);
        writeMap(batch.sourceMaterial.secondaryTexture);
        for (quint8 value : batch.sourceMaterial.diffuse) out << value;
        for (quint8 value : batch.sourceMaterial.emission) out << value;
        for (quint8 value : batch.sourceMaterial.specular) out << value;
        out << batch.boundsMin.x << batch.boundsMin.y << batch.boundsMin.z
            << batch.boundsMax.x << batch.boundsMax.y << batch.boundsMax.z << 1.0f << 0.0f;
    }
    out << globalMin.x << globalMin.y << globalMin.z << globalMax.x << globalMax.y << globalMax.z;
    if (out.status() != QDataStream::Ok) {
        if (error) *error = QStringLiteral("Failed while writing %1").arg(skinFile.fileName());
        return false;
    }
    skinFile.close();

    QFile bsiFile(base + QStringLiteral(".bsi"));
    if (!bsiFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(bsiFile.fileName(), bsiFile.errorString());
        return false;
    }
    QDataStream bsi(&bsiFile);
    setupStream(bsi);
    bsi << quint32(batches.size());
    for (const SkinBatch &batch : batches) {
        bsi << batch.material << quint32(batch.bones.size());
        for (quint32 bone : batch.bones) bsi << bone;
    }
    if (bsi.status() != QDataStream::Ok) {
        if (error) *error = QStringLiteral("Failed while writing %1").arg(bsiFile.fileName());
        return false;
    }
    return true;
}

void addMessage(QStringList *messages, const QString &path, const QString &message)
{
    messages->append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), message));
}

} // namespace

QStringList convertFiles(const QStringList &paths, const ConverterOptions &options)
{
    QStringList messages;
    QStringList msbFiles, borFiles, bobFiles, fbxFiles;
    QSet<QString> unique;
    for (const QString &rawPath : paths) {
        const QString path = QFileInfo(rawPath).absoluteFilePath();
        if (unique.contains(path)) continue;
        unique.insert(path);
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == QStringLiteral("msb")) msbFiles.append(path);
        else if (suffix == QStringLiteral("bor")) borFiles.append(path);
        else if (suffix == QStringLiteral("bob")) bobFiles.append(path);
        else if (suffix == QStringLiteral("fbx")) fbxFiles.append(path);
        else addMessage(&messages, path, QStringLiteral("ignored unsupported extension"));
    }

    for (const QString &meshPath : msbFiles) {
        Mesh mesh;
        QString error;
        if (!readMsb(meshPath, &mesh, &error)) { addMessage(&messages, meshPath, error); continue; }
        const QString wantedStem = stem(meshPath);
        QString borPath;
        for (const QString &candidate : borFiles) if (stem(candidate) == wantedStem) { borPath = candidate; break; }
        Skeleton skeleton;
        const Skeleton *skeletonPtr = nullptr;
        if (!borPath.isEmpty()) {
            if (!readBor(borPath, &skeleton, &error)) { addMessage(&messages, borPath, error); continue; }
            skeletonPtr = &skeleton;
        }
        const QString output = basePath(meshPath) + QStringLiteral(".fbx");
        if (exportFbx(output, mesh, skeletonPtr, nullptr, options.invertUv, options.invertNormals, &error))
            addMessage(&messages, meshPath, QStringLiteral("exported %1").arg(QFileInfo(output).fileName()));
        else addMessage(&messages, meshPath, error);
    }

    if (borFiles.size() == 1) {
        Skeleton skeleton;
        QString error;
        if (readBor(borFiles.first(), &skeleton, &error)) {
            for (const QString &bobPath : bobFiles) {
                Animation animation;
                if (!readBob(bobPath, &animation, &error)) { addMessage(&messages, bobPath, error); continue; }
                if (animation.tracks.size() != skeleton.bones.size()) {
                    addMessage(&messages, bobPath, QStringLiteral("bone count does not match the selected BOR file"));
                    continue;
                }
                Mesh noMesh;
                const QString output = basePath(bobPath) + QStringLiteral(".fbx");
                if (exportFbx(output, noMesh, &skeleton, &animation, options.invertUv, options.invertNormals, &error))
                    addMessage(&messages, bobPath, QStringLiteral("exported animation to %1").arg(QFileInfo(output).fileName()));
                else addMessage(&messages, bobPath, error);
            }
        } else addMessage(&messages, borFiles.first(), error);
    } else if (!bobFiles.isEmpty()) {
        for (const QString &bobPath : bobFiles)
            addMessage(&messages, bobPath, QStringLiteral("animation export needs exactly one BOR file in the same conversion batch"));
    }

    for (const QString &fbxPath : fbxFiles) {
        FbxImport imported;
        QString error;
        if (!importFbx(fbxPath, &imported, options.invertUv, options.invertNormals, &error)) {
            addMessage(&messages, fbxPath, error);
            continue;
        }
        const QString outputBase = basePath(fbxPath);
        if (imported.hasMesh) {
            const QString msbPath = outputBase + QStringLiteral(".msb");
            if (!writeMsb(msbPath, imported.mesh, &error)) { addMessage(&messages, fbxPath, error); continue; }
            if (imported.hasSkin && imported.hasSkeleton) {
                if (!writeBor(outputBase + QStringLiteral(".bor"), imported.skeleton, &error)) { addMessage(&messages, fbxPath, error); continue; }
                if (!writeSkinFiles(outputBase, imported.mesh, imported.skeleton, &error)) { addMessage(&messages, fbxPath, error); continue; }
                addMessage(&messages, fbxPath, QStringLiteral("imported rigged mesh (rename .msb2 to .msb before placing it in skinning/b20)"));
            } else addMessage(&messages, fbxPath, QStringLiteral("imported mesh to %1").arg(QFileInfo(msbPath).fileName()));
        } else if (imported.hasSkeleton && imported.hasAnimation) {
            const QString bobPath = outputBase + QStringLiteral(".bob");
            if (writeBob(bobPath, imported.animation, &error)) addMessage(&messages, fbxPath, QStringLiteral("imported animation to %1").arg(QFileInfo(bobPath).fileName()));
            else addMessage(&messages, fbxPath, error);
        } else {
            addMessage(&messages, fbxPath, QStringLiteral("no mesh or animated skeleton found"));
        }
    }

    if (messages.isEmpty()) messages.append(QStringLiteral("Select one or more .msb, .bor/.bob, or .fbx files."));
    return messages;
}

} // namespace sf
