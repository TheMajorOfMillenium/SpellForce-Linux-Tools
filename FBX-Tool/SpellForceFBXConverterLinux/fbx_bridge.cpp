#include "fbx_bridge.h"

#include "third_party/ufbx/ufbx.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <QStringConverter>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace sf {
namespace {

constexpr double kFbxTicksPerSecond = 46186158000.0;
constexpr double kPi = 3.14159265358979323846;

QString fromUfbx(ufbx_string value)
{
    return QString::fromUtf8(value.data ? value.data : "", int(value.length));
}

QString escaped(QString value)
{
    value.replace('\\', "\\\\");
    value.replace('"', "\\\"");
    value.replace('\n', " ");
    value.replace('\r', " ");
    return value;
}

QString f(double value)
{
    if (!std::isfinite(value)) value = 0.0;
    return QString::number(value, 'g', 12);
}

QString vector3(double x, double y, double z)
{
    return f(x) + QLatin1Char(',') + f(y) + QLatin1Char(',') + f(z);
}

QString vector3(const Vec3 &v) { return vector3(v.x, v.y, v.z); }

Vec3 fromUfbx(ufbx_vec3 v) { return {float(v.x), float(v.y), float(v.z)}; }
Quat fromUfbx(ufbx_quat q) { return {float(q.w), float(q.x), float(q.y), float(q.z)}; }

Vec3 transformPosition(const ufbx_matrix &matrix, ufbx_vec3 value)
{
    return fromUfbx(ufbx_transform_position(&matrix, value));
}

void writeArray(QTextStream &out, const QString &name, const QVector<double> &values)
{
    out << "\t\t" << name << ": *" << values.size() << " {\n\t\t\ta: ";
    for (qsizetype i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        if (i % 12 == 0 && i) out << "\n\t\t\t";
        out << f(values[i]);
    }
    out << "\n\t\t}\n";
}

struct ExportCorner { Vec3 normal; Vec2 uv; };
struct ExportPolygon { quint32 material = 0; quint32 points[3] = {0, 0, 0}; ExportCorner corners[3]; };

struct ExportMesh {
    QVector<Vec3> points;
    QVector<ExportPolygon> polygons;
    QVector<quint32> sourceIds;
    QMap<quint32, quint32> pointBySourceId;
    QVector<Material> materials;
};

ExportMesh makeExportMesh(const Mesh &mesh, bool invertUv, bool invertNormals)
{
    ExportMesh result;
    std::map<quint32, Vec3> pointMap;
    for (const MeshBuffer &buffer : mesh.buffers) {
        for (const Vertex &vertex : buffer.vertices) pointMap.emplace(vertex.id, vertex.position);
    }
    for (const auto &entry : pointMap) {
        const quint32 outputIndex = quint32(result.points.size());
        result.pointBySourceId.insert(entry.first, outputIndex);
        result.sourceIds.append(entry.first);
        result.points.append(entry.second);
    }
    result.materials.reserve(mesh.buffers.size());
    for (const MeshBuffer &buffer : mesh.buffers) result.materials.append(buffer.material);

    for (qsizetype materialIndex = 0; materialIndex < mesh.buffers.size(); ++materialIndex) {
        const MeshBuffer &buffer = mesh.buffers[materialIndex];
        for (const Triangle &triangle : buffer.triangles) {
            const quint16 local[3] = {triangle.a, triangle.b, triangle.c};
            ExportPolygon polygon;
            polygon.material = quint32(materialIndex);
            for (int corner = 0; corner < 3; ++corner) {
                const Vertex &vertex = buffer.vertices[local[corner]];
                polygon.points[corner] = result.pointBySourceId.value(vertex.id);
                polygon.corners[corner].normal = vertex.normal;
                if (invertNormals) {
                    polygon.corners[corner].normal.x *= -1.0f;
                    polygon.corners[corner].normal.y *= -1.0f;
                    polygon.corners[corner].normal.z *= -1.0f;
                }
                polygon.corners[corner].uv = {vertex.uv.x, (invertUv ? vertex.uv.y : 1.0f - vertex.uv.y)};
            }
            result.polygons.append(polygon);
        }
    }
    return result;
}

void writeModel(QTextStream &out, qint64 id, const QString &name, const QString &type,
                const Vec3 &translation = {}, const Vec3 &rotation = {}, const Vec3 &scale = {1, 1, 1})
{
    out << "\tModel: " << id << ", \"Model::" << escaped(name) << "\", \"" << type << "\" {\n"
        << "\t\tVersion: 232\n\t\tProperties70:  {\n"
        << "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\",\"A\"," << vector3(translation) << "\n"
        << "\t\t\tP: \"Lcl Rotation\", \"Lcl Rotation\", \"\",\"A\"," << vector3(rotation) << "\n"
        << "\t\t\tP: \"Lcl Scaling\", \"Lcl Scaling\", \"\",\"A\"," << vector3(scale) << "\n"
        << "\t\t}\n\t\tShading: T\n\t\tCulling: \"CullingOff\"\n\t}\n";
}

void writeMaterial(QTextStream &out, qint64 id, const Material &material, const QString &name)
{
    const double r = material.diffuse[2] / 255.0;
    const double g = material.diffuse[1] / 255.0;
    const double b = material.diffuse[0] / 255.0;
    const double sr = material.specular[2] / 255.0;
    const double sg = material.specular[1] / 255.0;
    const double sb = material.specular[0] / 255.0;
    const double er = material.emission[2] / 255.0;
    const double eg = material.emission[1] / 255.0;
    const double eb = material.emission[0] / 255.0;
    out << "\tMaterial: " << id << ", \"Material::" << escaped(name) << "\", \"\" {\n"
        << "\t\tVersion: 102\n\t\tShadingModel: \"phong\"\n\t\tMultiLayer: 0\n"
        << "\t\tProperties70:  {\n"
        << "\t\t\tP: \"DiffuseColor\", \"Color\", \"\",\"A\"," << vector3(r, g, b) << "\n"
        << "\t\t\tP: \"SpecularColor\", \"Color\", \"\",\"A\"," << vector3(sr, sg, sb) << "\n"
        << "\t\t\tP: \"EmissiveColor\", \"Color\", \"\",\"A\"," << vector3(er, eg, eb) << "\n"
        << "\t\t\tP: \"TransparencyFactor\", \"Number\", \"\",\"A\"," << f(1.0 - material.mainTexture.alpha / 255.0) << "\n"
        << "\t\t\tP: \"DepthBias\", \"double\", \"\",\"A\"," << int(material.mainTexture.depthBias) << "\n"
        << "\t\t\tP: \"RenderMode\", \"int\", \"\",\"A\"," << int(material.mainTexture.renderMode) << "\n"
        << "\t\t\tP: \"TextureFlags\", \"int\", \"\",\"A\"," << int(material.mainTexture.flags) << "\n"
        << "\t\t\tP: \"WrapMode\", \"int\", \"\",\"A\",0\n"
        << "\t\t}\n\t}\n";
}

Vec3 quatEuler(const Quat &q)
{
    const double sinr = 2.0 * (q.w * q.x + q.y * q.z);
    const double cosr = 1.0 - 2.0 * (q.x * q.x + q.y * q.y);
    const double x = std::atan2(sinr, cosr);
    const double sinp = 2.0 * (q.w * q.y - q.z * q.x);
    const double y = std::abs(sinp) >= 1.0 ? std::copysign(kPi / 2.0, sinp) : std::asin(sinp);
    const double siny = 2.0 * (q.w * q.z + q.x * q.y);
    const double cosy = 1.0 - 2.0 * (q.y * q.y + q.z * q.z);
    const double z = std::atan2(siny, cosy);
    const double degrees = 180.0 / kPi;
    return {float(x * degrees), float(y * degrees), float(z * degrees)};
}

bool writeFbxFile(const QString &path, const Mesh &mesh, const Skeleton *skeleton,
                  const Animation *animation, bool invertUv, bool invertNormals, QString *error)
{
    if (mesh.buffers.isEmpty() && (!skeleton || skeleton->bones.isEmpty())) {
        if (error) *error = QStringLiteral("Cannot write FBX without mesh buffers or a skeleton");
        return false;
    }
    const ExportMesh data = mesh.buffers.isEmpty() ? ExportMesh{} : makeExportMesh(mesh, invertUv, invertNormals);
    const bool hasGeometry = !data.points.isEmpty() && !data.polygons.isEmpty();
    if (!hasGeometry && mesh.buffers.size() > 0) {
        if (error) *error = QStringLiteral("Cannot write FBX without vertices and triangles");
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (error) *error = QStringLiteral("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    const QString name = QFileInfo(path).completeBaseName();
    const qint64 meshModelId = 1;
    const qint64 geometryId = 2;
    const qint64 firstMaterialId = 10;
    const qint64 firstTextureId = firstMaterialId + data.materials.size() + 5;
    const qint64 firstBoneId = firstTextureId + data.materials.size() + 5;
    const bool hasSkeleton = skeleton && !skeleton->bones.isEmpty();
    const bool skinned = hasGeometry && hasSkeleton;
    const bool hasAnimation = animation && !animation->tracks.isEmpty() && hasSkeleton;
    const qint64 skinId = firstBoneId + (hasSkeleton ? skeleton->bones.size() : 0) + 10;
    const qint64 firstClusterId = skinId + 1;
    const qint64 animStackId = firstClusterId + (skinned ? skeleton->bones.size() : 0) + 10;
    const qint64 animLayerId = animStackId + 1;
    qint64 totalCurves = 0;
    const qint64 textureCount = std::count_if(data.materials.cbegin(), data.materials.cend(), [](const Material &m) { return !m.mainTexture.name.isEmpty(); });
    if (hasAnimation) {
        for (qsizetype i = 0; i < animation->tracks.size() && i < skeleton->bones.size(); ++i)
            totalCurves += (animation->tracks[i].positions.isEmpty() ? 0 : 6) + (animation->tracks[i].rotations.isEmpty() ? 0 : 6);
    }

    out << "; FBX 7.4.0 project file\n; Native SpellForce FBX Tool\n\n"
        << "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n\tCreator: \"SpellForce FBX Tool\"\n}\n"
        << "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
        << "\t\tP: \"UpAxis\", \"int\", \"Integer\",\"\",1\n"
        << "\t\tP: \"UpAxisSign\", \"int\", \"Integer\",\"\",1\n"
        << "\t\tP: \"FrontAxis\", \"int\", \"Integer\",\"\",2\n"
        << "\t\tP: \"FrontAxisSign\", \"int\", \"Integer\",\"\",1\n"
        << "\t\tP: \"CoordAxis\", \"int\", \"Integer\",\"\",0\n"
        << "\t\tP: \"CoordAxisSign\", \"int\", \"Integer\",\"\",1\n"
        << "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\",\"\",1\n"
        << "\t}\n}\n"
        << "Documents:  {\n\tCount: 1\n\tDocument: 123456789, \"Scene\", \"Scene\" {\n\t\tRootNode: 0\n\t}\n}\n"
        << "References:  { }\n"
        << "Definitions:  {\n\tVersion: 100\n\tCount: " << ((hasGeometry ? 2 + data.materials.size() + textureCount : 0) + (hasSkeleton ? skeleton->bones.size() : 0) + (skinned ? 1 + skeleton->bones.size() : 0) + (hasAnimation ? 2 + totalCurves + animation->tracks.size() * 2 : 0)) << "\n"
        << "\tObjectType: \"Model\" { Count: " << ((hasGeometry ? 1 : 0) + (hasSkeleton ? skeleton->bones.size() : 0)) << " }\n"
        << "\tObjectType: \"Geometry\" { Count: " << (hasGeometry ? 1 : 0) << " }\n"
        << "\tObjectType: \"Material\" { Count: " << data.materials.size() << " }\n"
        << "\tObjectType: \"Texture\" { Count: " << textureCount << " }\n";
    if (skinned) out << "\tObjectType: \"Deformer\" { Count: " << 1 + skeleton->bones.size() << " }\n";
    if (hasAnimation) {
        out << "\tObjectType: \"AnimationStack\" { Count: 1 }\n"
            << "\tObjectType: \"AnimationLayer\" { Count: 1 }\n"
            << "\tObjectType: \"AnimationCurveNode\" { Count: " << animation->tracks.size() * 2 << " }\n"
            << "\tObjectType: \"AnimationCurve\" { Count: " << totalCurves << " }\n";
    }
    out << "}\nObjects:  {\n";
    if (hasGeometry) {
    writeModel(out, meshModelId, name, QStringLiteral("Mesh"));

    out << "\tGeometry: " << geometryId << ", \"Geometry::" << escaped(name) << "\", \"Mesh\" {\n"
        << "\t\tGeometryVersion: 124\n";
    QVector<double> coords;
    coords.reserve(data.points.size() * 3);
    for (const Vec3 &v : data.points) { coords << v.x << v.y << v.z; }
    writeArray(out, QStringLiteral("Vertices"), coords);
    QVector<double> polygonIndices;
    polygonIndices.reserve(data.polygons.size() * 3);
    QVector<double> normals;
    QVector<double> uvs;
    QVector<double> materialIndices;
    for (const ExportPolygon &polygon : data.polygons) {
        polygonIndices << polygon.points[0] << polygon.points[1] << -(double(polygon.points[2]) + 1.0);
        materialIndices << polygon.material;
        for (int j = 0; j < 3; ++j) {
            normals << polygon.corners[j].normal.x << polygon.corners[j].normal.y << polygon.corners[j].normal.z;
            uvs << polygon.corners[j].uv.x << polygon.corners[j].uv.y;
        }
    }
    writeArray(out, QStringLiteral("PolygonVertexIndex"), polygonIndices);
    out << "\t\tLayerElementNormal: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"\"\n\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"Direct\"\n";
    writeArray(out, QStringLiteral("Normals"), normals);
    out << "\t\t}\n\t\tLayerElementUV: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"UVChannel_1\"\n\t\t\tMappingInformationType: \"ByPolygonVertex\"\n\t\t\tReferenceInformationType: \"Direct\"\n";
    writeArray(out, QStringLiteral("UV"), uvs);
    out << "\t\t}\n\t\tLayerElementMaterial: 0 {\n\t\t\tVersion: 101\n\t\t\tName: \"\"\n\t\t\tMappingInformationType: \"ByPolygon\"\n\t\t\tReferenceInformationType: \"IndexToDirect\"\n";
    writeArray(out, QStringLiteral("Materials"), materialIndices);
    out << "\t\t}\n\t\tLayer: 0 {\n\t\t\tVersion: 100\n"
        << "\t\t\tLayerElement: { Type: \"LayerElementNormal\" TypedIndex: 0 }\n"
        << "\t\t\tLayerElement: { Type: \"LayerElementUV\" TypedIndex: 0 }\n"
        << "\t\t\tLayerElement: { Type: \"LayerElementMaterial\" TypedIndex: 0 }\n\t\t}\n\t}\n";

    for (qsizetype i = 0; i < data.materials.size(); ++i) {
        const qint64 materialId = firstMaterialId + i;
        writeMaterial(out, materialId, data.materials[i], QStringLiteral("Material_%1").arg(i));
        const QString textureName = data.materials[i].mainTexture.name;
        if (!textureName.isEmpty()) {
            const qint64 textureId = firstTextureId + i;
            const QString textureFile = textureName.endsWith(QStringLiteral(".dds"), Qt::CaseInsensitive)
                    ? textureName : textureName + QStringLiteral(".dds");
            out << "\tTexture: " << textureId << ", \"Texture::" << escaped(textureName) << "\", \"TextureVideoClip\" {\n"
                << "\t\tType: \"TextureVideoClip\"\n\t\tVersion: 202\n"
                << "\t\tTextureName: \"Texture::" << escaped(textureName) << "\"\n"
                << "\t\tMedia: \"" << escaped(textureFile) << "\"\n"
                << "\t\tFileName: \"" << escaped(textureFile) << "\"\n"
                << "\t\tRelativeFilename: \"" << escaped(textureFile) << "\"\n"
                << "\t\tModelUVTranslation: 0,0\n\t\tModelUVScaling: 1,1\n\t\tTexture_Alpha_Source: \"None\"\n"
                << "\t\tCropping: 0,0,0,0\n\t}\n";
        }
    }
    }

    if (hasSkeleton) {
        for (qsizetype i = 0; i < skeleton->bones.size(); ++i) {
            const Bone &bone = skeleton->bones[i];
            writeModel(out, firstBoneId + i, bone.name, QStringLiteral("LimbNode"), bone.position, quatEuler(bone.rotation));
        }
    }
    if (skinned) {
        out << "\tDeformer: " << skinId << ", \"Deformer::Skin\", \"Skin\" {\n\t\tVersion: 101\n\t\tLink_DeformAcuracy: 50\n\t}\n";
        for (qsizetype i = 0; i < skeleton->bones.size(); ++i) {
            const Bone &bone = skeleton->bones[i];
            QVector<double> indices, weights;
            for (const Weight &weight : bone.weights) {
                const auto point = data.pointBySourceId.constFind(weight.vertex);
                if (point == data.pointBySourceId.cend()) continue;
                indices << point.value();
                weights << weight.value;
            }
            const qint64 clusterId = firstClusterId + i;
            out << "\tDeformer: " << clusterId << ", \"SubDeformer::" << escaped(bone.name) << "\", \"Cluster\" {\n"
                << "\t\tVersion: 100\n\t\tUserData: \"\",\"\"\n";
            writeArray(out, QStringLiteral("Indexes"), indices);
            writeArray(out, QStringLiteral("Weights"), weights);
            QVector<double> identity = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
            QVector<double> bind = identity;
            bind[12] = bone.position.x; bind[13] = bone.position.y; bind[14] = bone.position.z;
            writeArray(out, QStringLiteral("Transform"), identity);
            writeArray(out, QStringLiteral("TransformLink"), bind);
            out << "\t}\n";
        }
    }

    if (hasAnimation) {
        double start = 0.0, end = 0.0;
        for (const AnimationTrack &track : animation->tracks) {
            for (const PositionKey &key : track.positions) { start = std::min(start, double(key.time)); end = std::max(end, double(key.time)); }
            for (const RotationKey &key : track.rotations) { start = std::min(start, double(key.time)); end = std::max(end, double(key.time)); }
        }
        out << "\tAnimationStack: " << animStackId << ", \"AnimStack::Take 001\", \"\" {\n"
            << "\t\tProperties70:  {\n\t\t\tP: \"LocalStart\", \"KTime\", \"Time\",\"\", " << f(start * kFbxTicksPerSecond) << "\n"
            << "\t\t\tP: \"LocalStop\", \"KTime\", \"Time\",\"\", " << f(end * kFbxTicksPerSecond) << "\n\t\t}\n\t}\n"
            << "\tAnimationLayer: " << animLayerId << ", \"AnimLayer::BaseLayer\", \"\" {\n\t\tWeight: 100\n\t\tMute: 0\n\t\tSolo: 0\n\t\tLock: 0\n\t}\n";
        qint64 curveId = animLayerId + 1;
        for (qsizetype bi = 0; bi < animation->tracks.size() && bi < skeleton->bones.size(); ++bi) {
            const AnimationTrack &track = animation->tracks[bi];
            const qint64 translationNode = curveId++;
            const qint64 rotationNode = curveId++;
            auto writeCurveNode = [&out](qint64 id, const QString &name, const Vec3 &value) {
                out << "\tAnimationCurveNode: " << id << ", \"AnimCurveNode::" << name << "\", \"\" {\n"
                    << "\t\tProperties70:  {\n"
                    << "\t\t\tP: \"d|X\", \"Number\", \"\",\"A\"," << f(value.x) << "\n"
                    << "\t\t\tP: \"d|Y\", \"Number\", \"\",\"A\"," << f(value.y) << "\n"
                    << "\t\t\tP: \"d|Z\", \"Number\", \"\",\"A\"," << f(value.z) << "\n"
                    << "\t\t}\n\t}\n";
            };
            Vec3 firstPosition{};
            Vec3 firstRotation{};
            if (!track.positions.isEmpty()) firstPosition = track.positions.first().value;
            if (!track.rotations.isEmpty()) firstRotation = quatEuler(track.rotations.first().value);
            writeCurveNode(translationNode, skeleton->bones[bi].name + QStringLiteral("_T"), firstPosition);
            writeCurveNode(rotationNode, skeleton->bones[bi].name + QStringLiteral("_R"), firstRotation);
            for (int channel = 0; channel < 3; ++channel) {
                auto emitCurve = [&](const QVector<double> &times, const QVector<double> &values, const QString &name) {
                    if (times.isEmpty()) return;
                    const qint64 id = curveId++;
                    out << "\tAnimationCurve: " << id << ", \"AnimCurve::" << escaped(name) << "\", \"\" {\n"
                        << "\t\tDefault: 0\n\t\tKeyVer: 4008\n";
                    QVector<double> fbxTimes;
                    QVector<double> flags, attrs, refCounts;
                    for (double time : times) fbxTimes << time * kFbxTicksPerSecond;
                    flags.fill(4.0, times.size());
                    attrs.fill(0.0, times.size() * 4);
                    refCounts.fill(1.0, times.size());
                    writeArray(out, QStringLiteral("KeyTime"), fbxTimes);
                    writeArray(out, QStringLiteral("KeyValueFloat"), values);
                    writeArray(out, QStringLiteral("KeyAttrFlags"), flags);
                    writeArray(out, QStringLiteral("KeyAttrDataFloat"), attrs);
                    writeArray(out, QStringLiteral("KeyAttrRefCount"), refCounts);
                    out << "\t}\n";
                };
                QVector<double> times, vals;
                if (!track.positions.isEmpty()) {
                    for (const PositionKey &key : track.positions) { times << key.time; vals << (channel == 0 ? key.value.x : channel == 1 ? key.value.y : key.value.z); }
                    emitCurve(times, vals, skeleton->bones[bi].name + QStringLiteral("_T"));
                }
                times.clear(); vals.clear();
                if (!track.rotations.isEmpty()) {
                    for (const RotationKey &key : track.rotations) {
                        const Vec3 euler = quatEuler(key.value);
                        times << key.time;
                        vals << (channel == 0 ? euler.x : channel == 1 ? euler.y : euler.z);
                    }
                    emitCurve(times, vals, skeleton->bones[bi].name + QStringLiteral("_R"));
                }
            }
        }
    }

    out << "}\nConnections:  {\n";
    if (hasGeometry) {
        out << "\tC: \"OO\", " << geometryId << ", " << meshModelId << "\n"
            << "\tC: \"OO\", " << meshModelId << ", 0\n";
    }
    for (qsizetype i = 0; hasGeometry && i < data.materials.size(); ++i) {
        out << "\tC: \"OO\", " << firstMaterialId + i << ", " << meshModelId << "\n";
        if (!data.materials[i].mainTexture.name.isEmpty())
            out << "\tC: \"OP\", " << firstTextureId + i << ", " << firstMaterialId + i << ", \"DiffuseColor\"\n";
    }
    if (hasSkeleton) {
        for (qsizetype i = 0; i < skeleton->bones.size(); ++i) {
            const qint64 boneModel = firstBoneId + i;
            const qint64 parentModel = skeleton->bones[i].parent >= 0 && skeleton->bones[i].parent < skeleton->bones.size()
                    ? firstBoneId + skeleton->bones[i].parent : 0;
            out << "\tC: \"OO\", " << boneModel << ", " << parentModel << "\n";
        }
    }
    if (skinned) {
        out << "\tC: \"OO\", " << skinId << ", " << geometryId << "\n";
        for (qsizetype i = 0; i < skeleton->bones.size(); ++i) {
            const qint64 boneModel = firstBoneId + i;
            const qint64 cluster = firstClusterId + i;
            out << "\tC: \"OO\", " << cluster << ", " << skinId << "\n"
                << "\tC: \"OO\", " << boneModel << ", " << cluster << "\n";
        }
    }
    if (hasAnimation) {
        out << "\tC: \"OO\", " << animLayerId << ", " << animStackId << "\n";
        qint64 curveId = animLayerId + 1;
        for (qsizetype bi = 0; bi < animation->tracks.size() && bi < skeleton->bones.size(); ++bi) {
            const AnimationTrack &track = animation->tracks[bi];
            const qint64 translationNode = curveId++;
            const qint64 rotationNode = curveId++;
            out << "\tC: \"OO\", " << translationNode << ", " << animLayerId << "\n"
                << "\tC: \"OO\", " << rotationNode << ", " << animLayerId << "\n"
                << "\tC: \"OP\", " << translationNode << ", " << (firstBoneId + bi) << ", \"Lcl Translation\"\n"
                << "\tC: \"OP\", " << rotationNode << ", " << (firstBoneId + bi) << ", \"Lcl Rotation\"\n";
            for (int c = 0; c < 6; ++c) {
                const QVector<PositionKey> &positions = track.positions;
                const QVector<RotationKey> &rotations = track.rotations;
                if ((c < 3 && positions.isEmpty()) || (c >= 3 && rotations.isEmpty())) continue;
                const qint64 curve = curveId++;
                const qint64 node = c < 3 ? translationNode : rotationNode;
                out << "\tC: \"OP\", " << curve << ", " << node << ", \"d|" << QChar(ushort('X' + (c % 3))) << "\"\n";
            }
        }
    }
    out << "}\nTakes:  {\n\tCurrent: \"Take 001\"\n}\n";
    if (out.status() != QTextStream::Ok || file.error() != QFileDevice::NoError) {
        if (error) *error = QStringLiteral("Failed while writing %1").arg(path);
        return false;
    }
    return true;
}

Material importMaterial(const ufbx_material *source)
{
    Material result;
    if (!source) return result;
    const ufbx_material_map &color = source->pbr.base_color;
    if (color.value_components >= 3) {
        result.diffuse[2] = quint8(std::clamp(color.value_vec4.x * 255.0, 0.0, 255.0));
        result.diffuse[1] = quint8(std::clamp(color.value_vec4.y * 255.0, 0.0, 255.0));
        result.diffuse[0] = quint8(std::clamp(color.value_vec4.z * 255.0, 0.0, 255.0));
    }
    if (color.texture) {
        QString path = fromUfbx(color.texture->relative_filename);
        if (path.isEmpty()) path = fromUfbx(color.texture->filename);
        path.replace('\\', '/');
        result.mainTexture.name = QFileInfo(path).completeBaseName();
        if (!result.mainTexture.name.isEmpty()) result.mainTexture.flags = 7;
    }
    const ufbx_material_map &opacity = source->pbr.opacity;
    if (opacity.has_value) result.mainTexture.alpha = quint8(std::clamp(opacity.value_real * 255.0, 0.0, 255.0));
    return result;
}

QString errorText(const ufbx_error &error)
{
    char buffer[2048]{};
    ufbx_format_error(buffer, sizeof(buffer), &error);
    return QString::fromUtf8(buffer);
}

} // namespace

bool exportFbx(const QString &path, const Mesh &mesh, const Skeleton *skeleton,
               const Animation *animation, bool invertUv, bool invertNormals, QString *error)
{
    return writeFbxFile(path, mesh, skeleton, animation, invertUv, invertNormals, error);
}

bool importFbx(const QString &path, FbxImport *result, bool invertUv, bool invertNormals, QString *error)
{
    if (!result) return false;
    const QByteArray pathBytes = QFile::encodeName(path);
    ufbx_error loadError{};
    ufbx_load_opts options{};
    options.generate_missing_normals = true;
    ufbx_scene *scene = ufbx_load_file(pathBytes.constData(), &options, &loadError);
    if (!scene) {
        if (error) *error = errorText(loadError);
        return false;
    }

    FbxImport parsed;
    QMap<const ufbx_node *, int> boneIndex;
    QSet<const ufbx_node *> boneNodes;
    for (size_t mi = 0; mi < scene->meshes.count; ++mi) {
        const ufbx_mesh *mesh = scene->meshes.data[mi];
        for (size_t si = 0; si < mesh->skin_deformers.count; ++si) {
            const ufbx_skin_deformer *skin = mesh->skin_deformers.data[si];
            if (skin->clusters.count > 0) parsed.hasSkin = true;
            for (size_t ci = 0; ci < skin->clusters.count; ++ci) {
                if (skin->clusters.data[ci]->bone_node) boneNodes.insert(skin->clusters.data[ci]->bone_node);
            }
        }
    }
    const QVector<const ufbx_node *> directBoneNodes = boneNodes.values().toVector();
    for (const ufbx_node *node : directBoneNodes) {
        for (const ufbx_node *parent = node->parent; parent; parent = parent->parent)
            if (parent->bone) boneNodes.insert(parent);
    }
    if (boneNodes.isEmpty()) {
        for (size_t ni = 0; ni < scene->nodes.count; ++ni)
            if (scene->nodes.data[ni]->bone) boneNodes.insert(scene->nodes.data[ni]);
    }
    QVector<const ufbx_node *> orderedBones;
    for (const ufbx_node *node : boneNodes) orderedBones.append(node);
    std::sort(orderedBones.begin(), orderedBones.end(), [](const ufbx_node *a, const ufbx_node *b) {
        if (a->node_depth != b->node_depth) return a->node_depth < b->node_depth;
        return fromUfbx(a->name) < fromUfbx(b->name);
    });
    for (const ufbx_node *node : orderedBones) {
        Bone bone;
        bone.id = quint32(parsed.skeleton.bones.size());
        bone.name = fromUfbx(node->name);
        bone.position = fromUfbx(node->local_transform.translation);
        bone.rotation = fromUfbx(node->local_transform.rotation);
        const ufbx_node *parent = node->parent;
        while (parent && !boneIndex.contains(parent)) parent = parent->parent;
        bone.parent = parent ? boneIndex.value(parent) : -1;
        boneIndex.insert(node, int(bone.id));
        parsed.skeleton.bones.append(bone);
    }
    parsed.hasSkeleton = !parsed.skeleton.bones.isEmpty();

    quint32 nextVertexId = 0;
    for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
        const ufbx_node *node = scene->nodes.data[ni];
        const ufbx_mesh *mesh = node->mesh;
        if (!mesh) continue;
        parsed.hasMesh = true;
        const size_t numMaterials = node->materials.count ? node->materials.count : std::max<size_t>(1, mesh->materials.count);
        QVector<int> bufferMap;
        bufferMap.reserve(qsizetype(numMaterials));
        const qsizetype firstBuffer = parsed.mesh.buffers.size();
        for (size_t mat = 0; mat < numMaterials; ++mat) {
            MeshBuffer buffer;
            const ufbx_material *material = nullptr;
            if (node->materials.count && mat < node->materials.count) material = node->materials.data[mat];
            else if (mat < mesh->materials.count) material = mesh->materials.data[mat];
            buffer.material = importMaterial(material);
            parsed.mesh.buffers.append(buffer);
            bufferMap.append(int(firstBuffer + mat));
        }

        QVector<QVector<QPair<int, float>>> weightsByVertex(qsizetype(mesh->num_vertices));
        if (mesh->skin_deformers.count > 0) {
            const ufbx_skin_deformer *skin = mesh->skin_deformers.data[0];
            for (size_t ci = 0; ci < skin->clusters.count; ++ci) {
                const ufbx_skin_cluster *cluster = skin->clusters.data[ci];
                const int bIndex = boneIndex.value(cluster->bone_node, -1);
                if (bIndex < 0) continue;
                const size_t count = std::min(cluster->vertices.count, cluster->weights.count);
                for (size_t wi = 0; wi < count; ++wi) {
                    const quint32 vertex = cluster->vertices.data[wi];
                    if (vertex < quint32(weightsByVertex.size())) weightsByVertex[int(vertex)].append(qMakePair(bIndex, float(cluster->weights.data[wi])));
                }
            }
        }

        const ufbx_matrix normalMatrix = ufbx_matrix_for_normals(&node->geometry_to_world);
        for (size_t fi = 0; fi < mesh->faces.count; ++fi) {
            const ufbx_face face = mesh->faces.data[fi];
            if (face.num_indices < 3) continue;
            quint32 materialIndex = mesh->face_material.count > fi ? mesh->face_material.data[fi] : 0;
            if (materialIndex >= quint32(bufferMap.size())) materialIndex = 0;
            MeshBuffer &buffer = parsed.mesh.buffers[bufferMap[int(materialIndex)]];
            QVector<quint32> triangulated((face.num_indices - 2) * 3);
            const uint32_t triangleCount = ufbx_triangulate_face(triangulated.data(), size_t(triangulated.size()), mesh, face);
            if (triangleCount == 0) continue;
            for (uint32_t triangleIndex = 0; triangleIndex < triangleCount; ++triangleIndex) {
                Triangle tri;
                for (int j = 0; j < 3; ++j) {
                    const quint32 meshIndex = triangulated[int(triangleIndex * 3) + j];
                    if (meshIndex >= mesh->vertex_indices.count) continue;
                    const quint32 controlPoint = mesh->vertex_indices.data[meshIndex];
                    if (controlPoint >= mesh->vertices.count) continue;
                    Vertex vertex;
                    ufbx_vec3 sourcePosition = mesh->vertices.data[controlPoint];
                    vertex.position = transformPosition(node->geometry_to_world, sourcePosition);
                    if (mesh->vertex_normal.exists && meshIndex < mesh->vertex_normal.indices.count) {
                        const ufbx_vec3 sourceNormal = ufbx_get_vertex_vec3(&mesh->vertex_normal, meshIndex);
                        vertex.normal = fromUfbx(ufbx_transform_direction(&normalMatrix, sourceNormal));
                    }
                    if (invertNormals) { vertex.normal.x *= -1; vertex.normal.y *= -1; vertex.normal.z *= -1; }
                    if (mesh->vertex_uv.exists && meshIndex < mesh->vertex_uv.indices.count) {
                        const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, meshIndex);
                        vertex.uv.x = float(uv.x);
                        vertex.uv.y = invertUv ? float(uv.y) : float(1.0 - uv.y);
                    }
                    vertex.id = nextVertexId++;
                    tri.material = 0;
                    if (j == 0) tri.a = quint16(buffer.vertices.size());
                    if (j == 1) tri.b = quint16(buffer.vertices.size());
                    if (j == 2) tri.c = quint16(buffer.vertices.size());
                    buffer.vertices.append(vertex);
                    if (controlPoint < quint32(weightsByVertex.size())) {
                        for (const auto &influence : weightsByVertex[int(controlPoint)]) {
                            Weight weight;
                            weight.vertex = vertex.id;
                            weight.position = vertex.position;
                            weight.value = influence.second;
                            parsed.skeleton.bones[influence.first].weights.append(weight);
                        }
                    }
                }
                buffer.triangles.append(tri);
            }
        }
    }

    if (parsed.hasMesh && !parsed.mesh.buffers.isEmpty()) {
        bool haveBounds = false;
        for (MeshBuffer &buffer : parsed.mesh.buffers) {
            if (buffer.vertices.isEmpty()) continue;
            buffer.boundsMin = buffer.boundsMax = buffer.vertices.first().position;
            for (const Vertex &v : buffer.vertices) {
                buffer.boundsMin.x = std::min(buffer.boundsMin.x, v.position.x);
                buffer.boundsMin.y = std::min(buffer.boundsMin.y, v.position.y);
                buffer.boundsMin.z = std::min(buffer.boundsMin.z, v.position.z);
                buffer.boundsMax.x = std::max(buffer.boundsMax.x, v.position.x);
                buffer.boundsMax.y = std::max(buffer.boundsMax.y, v.position.y);
                buffer.boundsMax.z = std::max(buffer.boundsMax.z, v.position.z);
            }
            if (!haveBounds) { parsed.mesh.boundsMin = buffer.boundsMin; parsed.mesh.boundsMax = buffer.boundsMax; haveBounds = true; }
            else {
                parsed.mesh.boundsMin.x = std::min(parsed.mesh.boundsMin.x, buffer.boundsMin.x);
                parsed.mesh.boundsMin.y = std::min(parsed.mesh.boundsMin.y, buffer.boundsMin.y);
                parsed.mesh.boundsMin.z = std::min(parsed.mesh.boundsMin.z, buffer.boundsMin.z);
                parsed.mesh.boundsMax.x = std::max(parsed.mesh.boundsMax.x, buffer.boundsMax.x);
                parsed.mesh.boundsMax.y = std::max(parsed.mesh.boundsMax.y, buffer.boundsMax.y);
                parsed.mesh.boundsMax.z = std::max(parsed.mesh.boundsMax.z, buffer.boundsMax.z);
            }
        }
        for (const MeshBuffer &buffer : parsed.mesh.buffers) {
            if (buffer.vertices.size() > 65535) {
                if (error) *error = QStringLiteral("FBX mesh has a material buffer larger than SpellForce's 16-bit vertex limit");
                ufbx_free_scene(scene);
                return false;
            }
        }
    }

    if (scene->anim_stacks.count > 0 && parsed.hasSkeleton) {
        const ufbx_anim_stack *stack = scene->anim_stacks.data[0];
        ufbx_bake_opts bakeOptions{};
        bakeOptions.trim_start_time = true;
        bakeOptions.resample_rate = 25.0;
        ufbx_error bakeError{};
        ufbx_baked_anim *baked = ufbx_bake_anim(scene, stack->anim, &bakeOptions, &bakeError);
        if (baked) {
            parsed.animation.tracks.resize(parsed.skeleton.bones.size());
            const double duration = std::max(0.0, baked->playback_duration);
            for (qsizetype bi = 0; bi < parsed.skeleton.bones.size(); ++bi) {
                AnimationTrack &track = parsed.animation.tracks[bi];
                track.rotationDuration = float(duration);
                track.positionDuration = float(duration);
                const ufbx_node *sourceNode = bi < orderedBones.size() ? orderedBones[bi] : nullptr;
                if (!sourceNode) continue;
                for (size_t bn = 0; bn < baked->nodes.count; ++bn) {
                    const ufbx_baked_node &bakedNode = baked->nodes.data[bn];
                    if (bakedNode.element_id != sourceNode->element_id) continue;
                    for (const ufbx_baked_vec3 &key : bakedNode.translation_keys) {
                        PositionKey outKey;
                        outKey.value = fromUfbx(key.value);
                        outKey.time = float(key.time);
                        track.positions.append(outKey);
                    }
                    for (const ufbx_baked_quat &key : bakedNode.rotation_keys) {
                        RotationKey outKey;
                        outKey.value = fromUfbx(key.value);
                        outKey.time = float(key.time);
                        track.rotations.append(outKey);
                    }
                    break;
                }
            }
            parsed.hasAnimation = false;
            for (const AnimationTrack &track : parsed.animation.tracks)
                parsed.hasAnimation = parsed.hasAnimation || !track.rotations.isEmpty() || !track.positions.isEmpty();
            ufbx_free_baked_anim(baked);
        } else if (error) {
            *error = QStringLiteral("Could not read animation stack: %1").arg(errorText(bakeError));
        }
    }
    ufbx_free_scene(scene);
    *result = std::move(parsed);
    return true;
}

} // namespace sf
