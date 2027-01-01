#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace sf {

struct Vec2 { float x = 0.0f, y = 0.0f; };
struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct Quat { float w = 1.0f, x = 0.0f, y = 0.0f, z = 0.0f; };

struct TextureMap {
    qint32 textureId = -1;
    quint8 unknown = 0;
    quint8 uvMode = 0;
    quint16 reserved = 0;
    quint8 renderMode = 0;
    quint8 alpha = 255;
    quint8 flags = 7;
    quint8 depthBias = 0;
    float tiling = 1.0f;
    QString name;
};

struct Material {
    TextureMap mainTexture;
    TextureMap secondaryTexture;
    quint8 diffuse[4] = {255, 255, 255, 0};
    quint8 emission[4] = {0, 0, 0, 0};
    quint8 specular[4] = {0, 0, 0, 0};
};

struct Vertex {
    Vec3 position;
    Vec3 normal;
    quint8 color[4] = {255, 255, 255, 255};
    Vec2 uv;
    quint32 id = 0;
};

struct Triangle {
    quint16 a = 0, b = 0, c = 0, material = 0;
};

struct MeshBuffer {
    QVector<Vertex> vertices;
    QVector<Triangle> triangles;
    Material material;
    Vec3 boundsMin;
    Vec3 boundsMax;
    float reserved[2] = {1.0f, 0.0f};
};

struct Mesh {
    QVector<MeshBuffer> buffers;
    Vec3 boundsMin;
    Vec3 boundsMax;
};

struct Weight {
    quint32 vertex = 0;
    Vec3 position;
    float value = 0.0f;
};

struct Bone {
    quint32 id = 0;
    qint32 parent = -1;
    QString name;
    Vec3 position;
    Quat rotation;
    QVector<Weight> weights;
};

struct Skeleton {
    QVector<Bone> bones;
};

struct RotationKey { Quat value; float time = 0.0f; };
struct PositionKey { Vec3 value; float time = 0.0f; };
struct AnimationTrack {
    quint32 rotationMode = 3;
    float rotationWeight = 1.0f;
    float rotationDuration = 0.0f;
    QVector<RotationKey> rotations;
    quint32 positionMode = 3;
    float positionWeight = 1.0f;
    float positionDuration = 0.0f;
    QVector<PositionKey> positions;
};

struct Animation {
    quint16 version = 256;
    QVector<AnimationTrack> tracks;
};

bool readMsb(const QString &path, Mesh *mesh, QString *error);
bool writeMsb(const QString &path, const Mesh &mesh, QString *error);
bool readBor(const QString &path, Skeleton *skeleton, QString *error);
bool writeBor(const QString &path, const Skeleton &skeleton, QString *error);
bool readBob(const QString &path, Animation *animation, QString *error);
bool writeBob(const QString &path, const Animation &animation, QString *error);

} // namespace sf
