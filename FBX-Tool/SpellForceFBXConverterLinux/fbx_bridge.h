#pragma once

#include "sf_formats.h"

#include <QString>

namespace sf {

struct FbxImport {
    Mesh mesh;
    Skeleton skeleton;
    Animation animation;
    bool hasMesh = false;
    bool hasSkeleton = false;
    bool hasSkin = false;
    bool hasAnimation = false;
};

bool importFbx(const QString &path, FbxImport *result, bool invertUv, bool invertNormals, QString *error);
bool exportFbx(const QString &path, const Mesh &mesh, const Skeleton *skeleton,
               const Animation *animation, bool invertUv, bool invertNormals, QString *error);

} // namespace sf
