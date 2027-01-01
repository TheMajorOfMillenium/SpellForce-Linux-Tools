#pragma once

#include <QStringList>

namespace sf {

struct ConverterOptions {
    bool invertUv = false;
    bool invertNormals = false;
};

QStringList convertFiles(const QStringList &paths, const ConverterOptions &options);

} // namespace sf
