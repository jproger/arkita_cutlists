#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace cutlists {

// Adapter for the standalone preview. The future Arkita launcher can provide its own Inspect.
class WorkModel {
public:
    explicit WorkModel(const QString &path);
    QJsonObject inspect(const QJsonObject &query) const;

private:
    QHash<QString, QJsonArray> collections_;
    QHash<QString, QString> definitionCollections_;
    QHash<QString, QJsonArray> sections_;
    QString rootCollection_;
    QJsonObject context_;
};

}
