#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace cutlists {

class WorkModel {
public:
    explicit WorkModel(const QString &path);
    explicit WorkModel(const QJsonObject &model);
    QJsonObject inspect(const QJsonObject &query) const;

private:
    QHash<QString, QJsonArray> collections_;
    QHash<QString, QString> definitionCollections_;
    QHash<QString, QJsonArray> sections_;
    QString rootCollection_;
    QJsonObject context_;
};

}
