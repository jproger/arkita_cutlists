#pragma once

#include <QByteArrayView>
#include <QJsonObject>

namespace cutlists {
QJsonObject parseBoundedJson(QByteArrayView input);
void checkGeometryReferences(const QJsonObject &record);
}
