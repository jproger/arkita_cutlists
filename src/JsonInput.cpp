#include "JsonInput.h"
#include "ResourceLimits.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <stdexcept>

namespace cutlists {
QJsonObject parseBoundedJson(QByteArrayView input) {
    if (input.size() > inputByteLimit)
        throw std::runtime_error("file_too_large");
    // Count each value, container and object key over the original bytes. Qt
    // still validates the JSON syntax after this allocation-free pass.
    qsizetype tokens = 0;
    int depth = 0;
    bool primitive = false;
    const auto charge = [&] {
        if (++tokens > jsonTokenLimit)
            throw std::runtime_error("json_structure_too_large");
    };
    if (input.startsWith("\xef\xbb\xbf")) input = input.sliced(3);
    for (qsizetype i = 0; i < input.size(); ++i) {
        switch (input[i]) {
        case '"':
            charge();
            primitive = false;
            while (++i < input.size() && input[i] != '"') {
                if (input[i] == '\\') ++i;
            }
            if (i >= input.size()) return {};
            break;
        case '{':
        case '[':
            charge();
            primitive = false;
            if (++depth > jsonDepthLimit)
                throw std::runtime_error("json_structure_too_large");
            break;
        case '}':
        case ']':
            primitive = false;
            if (--depth < 0) return {};
            break;
        case ':':
        case ',':
        case ' ':
        case '\t':
        case '\r':
        case '\n':
            primitive = false;
            break;
        default:
            if (!primitive) charge();
            primitive = true;
            break;
        }
    }
    if (depth != 0) return {};
    return QJsonDocument::fromJson(QByteArray::fromRawData(input.data(), input.size())).object();
}

void checkGeometryReferences(const QJsonObject &record) {
    const auto checkId = [](const QJsonValue &value) {
        if (!value.isString() || value.toStringView().empty() || value.toStringView().size() > referenceLengthLimit)
            throw std::runtime_error("geometry_reference_limit");
    };
    for (const auto *key : {"id", "collectionId", "startVertexId", "endVertexId", "outerLoopId", "tagId",
                            "materialId", "curveId", "frontMaterialId", "backMaterialId",
                            "frontUvMappingId", "backUvMappingId"}) {
        const auto value = record.value(QLatin1StringView(key));
        if (!value.isUndefined() && value.toStringView().size() > referenceLengthLimit)
            throw std::runtime_error("geometry_reference_limit");
    }
    for (const auto *key : {"edges", "edgeIds", "innerLoopIds", "attributeDictionaryIds"}) {
        const auto value = record.value(QLatin1StringView(key));
        if (value.isUndefined()) continue;
        if (!value.isArray()) throw std::runtime_error("geometry_reference_limit");
        const auto refs = value.toArray();
        if (refs.size() > geometryReferenceLimit)
            throw std::runtime_error("geometry_reference_limit");
        const bool edgeUses = QLatin1StringView(key) == "edges";
        for (const auto &ref : refs) {
            if (edgeUses)
                checkId(ref.toObject().value("edgeId"));
            else
                checkId(ref);
        }
    }
}
}
