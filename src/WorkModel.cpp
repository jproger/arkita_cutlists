#include "WorkModel.h"
#include "JsonInput.h"
#include "ResourceLimits.h"

#include <QFile>
#include <QtEndian>
#include <algorithm>
#include <stdexcept>
#include <zlib.h>

namespace cutlists {
namespace {
constexpr QByteArrayView magic = "ARKT";
constexpr char containerVersion = 1;
constexpr qsizetype sizeOffset = magic.size() + 1;
constexpr qsizetype dataOffset = sizeOffset + sizeof(quint32);

QByteArray readDocument(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("file_unreadable");
    if (file.size() > inputByteLimit)
        throw std::runtime_error("file_too_large");
    auto bytes = file.read(inputByteLimit + 1);
    if (bytes.size() > inputByteLimit)
        throw std::runtime_error("file_too_large");
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error("file_unreadable");
    if (!bytes.startsWith(magic))
        return bytes;
    if (bytes.size() <= dataOffset || bytes.at(magic.size()) != containerVersion)
        throw std::runtime_error("unsupported_document");
    const auto decodedSize = qFromBigEndian<quint32>(bytes.constData() + sizeOffset);
    if (decodedSize > inputByteLimit)
        throw std::runtime_error("file_too_large");
    if (decodedSize == 0)
        throw std::runtime_error("invalid_document");
    QByteArray decoded(decodedSize, Qt::Uninitialized);
    auto outputSize = uLongf(decodedSize);
    const auto inputSize = uLong(bytes.size() - dataOffset);
    auto consumed = inputSize;
    if (uncompress2(reinterpret_cast<Bytef *>(decoded.data()), &outputSize,
                    reinterpret_cast<const Bytef *>(bytes.constData() + dataOffset), &consumed) != Z_OK ||
        outputSize != decodedSize || consumed != inputSize)
        throw std::runtime_error("invalid_document");
    return decoded;
}

QString field(const QJsonObject &object, const char *key) {
    const auto value = object.value(QLatin1StringView(key));
    if (value.toStringView().size() > referenceLengthLimit)
        throw std::runtime_error("invalid_document");
    return value.toString();
}
}

WorkModel::WorkModel(const QString &path) : WorkModel(parseBoundedJson(readDocument(path))) {}

WorkModel::WorkModel(const QJsonObject &model) {
    const auto header = model.value("header").toObject();
    if (model.value("kind") != "architaWorkDocument")
        throw std::runtime_error("invalid_document");
    if (model.value("domain") != "model3D" || model.value("formatVersion") != "0.1.0" ||
        header.value("schemaVersion") != "1.0.0" || header.value("kind") != "archita_document" ||
        header.value("world").toObject().value("lengthUnit") != "metre")
        throw std::runtime_error("unsupported_document");

    qsizetype remaining = recordLimit;
    for (const auto *family : {"geometry", "hierarchy", "appearance", "visibility"}) {
        if (!model.value(QLatin1StringView(family)).isArray())
            throw std::runtime_error("invalid_document");
        const auto count = model.value(QLatin1StringView(family)).toArray().size();
        if (count > remaining)
            throw std::runtime_error("model_too_large");
        remaining -= count;
    }

    for (const auto &item : model.value("geometry").toArray()) {
        const auto record = item.toObject();
        checkGeometryReferences(record);
        const auto collection = field(record, "collectionId");
        if (collection.isEmpty())
            throw std::runtime_error("invalid_document");
        collections_[collection].append(item);
    }
    for (const auto &item : model.value("hierarchy").toArray()) {
        const auto record = item.toObject();
        if (record.value("kind") == "definition") {
            const auto id = field(record, "id");
            const auto collection = field(record, "ownedCollectionId");
            if (id.isEmpty() || collection.isEmpty() || definitionCollections_.contains(id))
                throw std::runtime_error("invalid_document");
            definitionCollections_.insert(id, collection);
            sections_["definitions"].append(item);
        } else {
            const auto collection = field(record, "collectionId");
            if (collection.isEmpty())
                throw std::runtime_error("invalid_document");
            collections_[collection].append(item);
        }
    }
    for (const auto &item : model.value("appearance").toArray())
        if (item.toObject().value("kind") == "material")
            sections_["materials"].append(item);
    for (const auto &item : model.value("visibility").toArray())
        if (item.toObject().value("kind") == "tag")
            sections_["tags"].append(item);

    rootCollection_ = definitionCollections_.value(field(model.value("model").toObject(), "rootDefinitionId"));
    const auto identity = field(header, "documentId");
    if (rootCollection_.isEmpty() || identity.isEmpty())
        throw std::runtime_error("invalid_document");
    context_ = {{"documentId", identity}, {"revision", header.value("revision")}, {"editPath", QJsonArray{}}};
}

QJsonObject WorkModel::inspect(const QJsonObject &query) const {
    const auto section = query.value("section").toString("entities");
    QJsonArray records;
    if (section == "entities") {
        const auto collection = query.contains("definitionId")
            ? definitionCollections_.value(field(query, "definitionId")) : rootCollection_;
        if (collection.isEmpty())
            return {{"error", "invalid_component_definition"}};
        records = collections_.value(collection);
    } else {
        records = sections_.value(section);
    }

    const auto offset = query.value("offset").toInt();
    const auto limit = query.value("limit").toInt(64);
    if (offset < 0 || limit < 1 || limit > 128 ||
        (query.contains("context") && query.value("context") != context_))
        return {{"error", "invalid_model_query"}};
    const auto end = std::min<qsizetype>(qsizetype(offset) + limit, records.size());
    QJsonArray items;
    for (auto i = qsizetype(offset); i < end; ++i)
        items.append(records.at(i));
    QJsonObject result{{"context", context_}, {"items", items}};
    if (end < records.size())
        result.insert("nextOffset", end);
    return result;
}
}
