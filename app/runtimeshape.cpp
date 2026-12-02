#include "runtimeshape.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace sb_app {

QString portableMarkerPath()
{
    if (QCoreApplication::instance() == nullptr) {
        return QString();
    }
    return QCoreApplication::applicationDirPath() + QLatin1Char('/') + kPortableMarkerName;
}

bool isPortableRuntime()
{
    const QString marker = portableMarkerPath();
    if (marker.isEmpty()) {
        return false;
    }
    return QFileInfo::exists(marker);
}

} // namespace sb_app
