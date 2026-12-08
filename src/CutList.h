#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QStringList>
#include <array>
#include <functional>
#include <vector>

class QIODevice;

namespace cutlists {

struct Row {
    QString name;
    QString material;
    std::array<qint64, 3> dimensions; // Hundredths of a millimetre.
    QStringList paths;
    QString materialId;
};

struct Report {
    std::vector<Row> rows;
    QStringList warnings;
};

using Inspect = std::function<QJsonObject(const QJsonObject &)>;
Report generate(const Inspect &inspect, const QStringList &selection, bool french);
Report generateForPaths(const Inspect &inspect, const QList<QStringList> &selection, bool french);
QString dimension(qint64 value, bool french);
QStringList headers(bool french);
bool writeCsv(QIODevice &output, const Report &report, bool french);

}
