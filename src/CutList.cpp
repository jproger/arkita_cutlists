#include "CutList.h"
#include "JsonInput.h"
#include "ResourceLimits.h"

#include <QHash>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace cutlists {
namespace {
using Point = std::array<double, 3>;
using Basis = std::array<Point, 3>;
using Records = QList<QJsonObject>;
constexpr Basis identity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
constexpr double tolerance = 1e-7; // Metres. Used for coincident corners.

double dot(const Point &a, const Point &b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

Basis appendTransform(const Basis &parent, const QJsonArray &matrix) {
    if (matrix.size() != 16)
        throw std::runtime_error("invalid_transform");
    Basis basis{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                basis[i][j] += parent[k][j] * matrix[i*4+k].toDouble();
    return basis;
}

QString field(const QJsonObject &record, const char *key) {
    return record.value(QLatin1StringView(key)).toString();
}

struct Box {
    QHash<QString, Point> vertices;
    QHash<QString, QJsonObject> edges;
    QHash<QString, QJsonArray> loops;
    Records faces;
    bool curved = false;

    bool read(const QJsonObject &record) {
        const auto kind = field(record, "kind");
        const auto id = field(record, "id");
        if (kind == "vertex") {
            const auto p = record.value("position").toArray();
            if (p.size() != 3)
                throw std::runtime_error("invalid_vertex");
            vertices.insert(id, {p[0].toDouble(), p[1].toDouble(), p[2].toDouble()});
        } else if (kind == "edge") {
            edges.insert(id, record);
        } else if (kind == "loop") {
            loops.insert(id, record.value("edges").toArray());
        } else if (kind == "face") {
            faces.append(record);
        } else if (kind == "curve") {
            curved = true;
        } else {
            return false;
        }
        return true;
    }

    bool empty() const { return vertices.isEmpty() && edges.isEmpty() && faces.isEmpty(); }

    std::optional<std::array<qint64, 3>> dimensions(const Basis &basis) const {
        if (curved || vertices.size() != 8 || edges.size() != 12 || faces.size() != 6 || loops.size() != 6)
            return {};
        auto low = vertices.constBegin().value();
        auto high = low;
        for (const auto &point : vertices)
            for (int i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], point[i]);
                high[i] = std::max(high[i], point[i]);
            }
        QHash<QString, unsigned> corners;
        QSet<unsigned> usedCorners;
        for (auto it = vertices.constBegin(); it != vertices.constEnd(); ++it) {
            unsigned corner = 0;
            for (int i = 0; i < 3; ++i) {
                if (high[i] - low[i] <= 2 * tolerance)
                    return {};
                if (std::abs(it.value()[i] - high[i]) <= tolerance)
                    corner |= 1u << i;
                else if (std::abs(it.value()[i] - low[i]) > tolerance)
                    return {};
            }
            corners.insert(it.key(), corner);
            usedCorners.insert(corner);
        }
        if (usedCorners.size() != 8)
            return {};
        QSet<unsigned> sides;
        QHash<QString, int> edgeUses;
        for (const auto &face : faces) {
            const auto loop = loops.value(field(face, "outerLoopId"));
            if (loop.size() != 4 || !face.value("innerLoopIds").toArray().isEmpty())
                return {};
            unsigned mask = 0;
            QString first, previous;
            for (const auto &use : loop) {
                const auto edgeId = field(use.toObject(), "edgeId");
                const auto edge = edges.value(edgeId);
                auto start = field(edge, "startVertexId"), end = field(edge, "endVertexId");
                if (use.toObject().value("reversed").toBool())
                    std::swap(start, end);
                if (!corners.contains(start) || !corners.contains(end) ||
                    (!previous.isEmpty() && previous != start) ||
                    std::popcount(corners.value(start) ^ corners.value(end)) != 1)
                    return {};
                if (first.isEmpty())
                    first = start;
                previous = end;
                mask |= 1u << corners.value(start);
                ++edgeUses[edgeId];
            }
            constexpr std::array<unsigned, 6> sideMasks{0x55, 0xaa, 0x33, 0xcc, 0x0f, 0xf0};
            if (previous != first || std::ranges::find(sideMasks, mask) == sideMasks.end())
                return {};
            sides.insert(mask);
        }
        if (sides.size() != 6 || edgeUses.size() != 12 ||
            std::ranges::any_of(edgeUses, [](int uses) { return uses != 2; }))
            return {};

        Point scale{};
        for (int i = 0; i < 3; ++i) {
            scale[i] = std::sqrt(dot(basis[i], basis[i]));
            if (!std::isfinite(scale[i]) || scale[i] <= 0)
                return {};
            for (int j = 0; j < i; ++j)
                if (std::abs(dot(basis[i], basis[j]) / scale[i] / scale[j]) > 1e-8)
                    return {};
        }
        Point size{};
        for (int i = 0; i < 3; ++i) {
            size[i] = (high[i] - low[i]) * scale[i] * 100000.;
            if (!std::isfinite(size[i]) || size[i] < .5 || size[i] >= double(std::numeric_limits<qint64>::max()))
                return {};
        }
        std::ranges::sort(size, std::greater{});
        if (size[2] * 2 > size[1])
            return {};
        return std::array<qint64, 3>{std::llround(size[0]), std::llround(size[1]), std::llround(size[2])};
    }
};

bool isOccurrence(const QJsonObject &item) {
    const auto kind = field(item, "kind");
    return kind == "componentInstance" || kind == "group";
}

QString pathText(const QStringList &path) {
    return path.join('/');
}

class Reader {
public:
    Reader(const Inspect &inspect, bool french) : inspect_(inspect), french_(french) {}

    Report run(const QList<QStringList> &selection, bool requireAllSelected) {
        if (selection.size() > 512)
            throw std::runtime_error("invalid_selection");
        const auto roots = page("entities");
        if (!context_.value("editPath").toArray().isEmpty())
            throw std::runtime_error("edit_context");
        for (const auto &path : selection) {
            if (path.isEmpty() || path.size() > 64 ||
                !std::ranges::all_of(path, [](const auto &id) { return validOccurrenceId(id); }))
                throw std::runtime_error("invalid_selection");
            selectedPaths_.insert(pathText(path));
        }
        sortedPaths_ = selectedPaths_.values();
        std::ranges::sort(sortedPaths_);
        unseenPaths_ = selectedPaths_;
        for (const auto &item : page("definitions"))
            definitions_.insert(field(item, "id"), item);
        for (const auto &item : page("materials"))
            materials_.insert(field(item, "id"), field(item, "name"));
        for (const auto &item : page("tags"))
            if (!item.value("visible").toBool(true))
                hiddenTags_.insert(field(item, "id"));
        visit(roots, {}, identity, {}, {}, {}, selection.isEmpty());
        if (requireAllSelected && !unseenPaths_.isEmpty())
            throw std::runtime_error("invalid_selection");
        for (auto &[key, row] : grouped_) {
            // Excel retains at most 32,767 characters per cell. IDs contain no JSON escapes.
            Row chunk{row.name, row.material, row.dimensions, {}, row.materialId};
            qsizetype characters = 2;
            for (const auto &path : row.paths) {
                if (characters + path.size() + 3 > 32767) {
                    report_.rows.push_back(std::move(chunk));
                    chargeReportText(row.name.size() + row.material.size() + row.materialId.size());
                    chunk = Row{row.name, row.material, row.dimensions, {}, row.materialId};
                    characters = 2;
                }
                chunk.paths.append(path);
                characters += path.size() + 3;
            }
            report_.rows.push_back(std::move(chunk));
        }
        if (omittedWarnings_)
            report_.warnings.append(QString::fromUtf8(french_ ? "%1 avertissements supplémentaires omis."
                                                              : "%1 additional warnings omitted.").arg(omittedWarnings_));
        return std::move(report_);
    }

private:
    void chargeVisits(qsizetype count) {
        if (count > remainingVisits_)
            throw std::runtime_error("model_too_large");
        remainingVisits_ -= count;
    }

    void chargeReportText(qsizetype count) {
        if (count > remainingReportText_)
            throw std::runtime_error("report_too_large");
        remainingReportText_ -= count;
    }

    Records page(const char *section, const QString &definition = {}) {
        QJsonObject query{{"section", section}, {"limit", 64}};
        if (!definition.isEmpty())
            query.insert("definitionId", definition);
        Records records;
        while (true) {
            chargeVisits(1);
            if (!context_.isEmpty())
                query.insert("context", context_);
            const auto result = inspect_(query);
            if (result.contains("error"))
                throw std::runtime_error(field(result, "error").toStdString());
            if (!result.value("context").isObject() || result.value("context").toObject().isEmpty() ||
                !result.value("items").isArray() ||
                (!context_.isEmpty() && context_ != result.value("context").toObject()))
                throw std::runtime_error("invalid_model_reply");
            context_ = result.value("context").toObject();
            const auto items = result.value("items").toArray();
            if (items.size() > 64)
                throw std::runtime_error("invalid_model_page");
            chargeVisits(items.size());
            for (const auto &item : items)
                records.append(checkedRecord(item.toObject()));
            if (!result.contains("nextOffset"))
                return records;
            const auto offset = result.value("nextOffset").toInt(-1);
            if (offset <= query.value("offset").toInt())
                throw std::runtime_error("invalid_model_page");
            query.insert("offset", offset);
        }
    }

    static QJsonObject checkedRecord(QJsonObject item) {
        // These fields are read and compared again for every instance of a definition.
        // Bound their size before caching the definition's records.
        checkGeometryReferences(item);
        for (const auto *key : {"kind", "definitionId", "punchHoleHostId"}) {
            if (item.value(QLatin1StringView(key)).toStringView().size() > referenceLengthLimit)
                throw std::runtime_error("invalid_document");
        }
        const auto name = item.value("name");
        if (name.toStringView().size() > reportLabelLimit * 3 || name.toString().size() > reportLabelLimit)
            throw std::runtime_error("report_too_large");
        return item;
    }

    bool hasSelectedDescendant(QString prefix) const {
        prefix.append(u'/');
        const auto candidate = std::ranges::lower_bound(sortedPaths_, prefix);
        return candidate != sortedPaths_.end() && candidate->startsWith(prefix);
    }

    void warn(const QString &name, const QStringList &path, const char *fr, const char *en) {
        if (report_.warnings.size() >= warningLimit - 1) {
            ++omittedWarnings_;
            return;
        }
        const auto message = QString::fromUtf8(french_ ? fr : en);
        if (path.isEmpty()) {
            report_.warnings.append(message);
            return;
        }
        const auto pathLimit = std::max<qsizetype>(0, warningTextLimit - reportLabelLimit - message.size() - 9);
        const auto cue = pathText(path);
        report_.warnings.append(QStringLiteral("%1 [%2] — %3").arg(
            name.left(reportLabelLimit).simplified(), cue.size() > pathLimit ? cue.left(pathLimit) + u'…' : cue, message));
    }

    void visit(const Records &records, const QStringList &path, const Basis &basis,
               const QString &name, const QString &paint, QStringList ancestors,
               bool included) {
        Box box;
        QSet<QString> punched;
        chargeVisits(records.size());
        chargeVisits(records.size());
        for (const auto &item : records)
            if (const auto host = field(item, "punchHoleHostId"); !host.isEmpty())
                punched.insert(host);

        bool unsupported = false;
        for (const auto &item : records) {
            const auto id = field(item, "id");
            const auto occurrence = isOccurrence(item);
            if (!occurrence && !included)
                continue;
            auto childPath = path;
            if (occurrence) {
                if (!validOccurrenceId(id))
                    throw std::runtime_error("invalid_document");
                childPath.append(id);
            }
            const auto key = occurrence && !selectedPaths_.isEmpty() ? pathText(childPath) : QString{};
            const auto selected = occurrence && selectedPaths_.contains(key);
            if (!included && !selected && !hasSelectedDescendant(key))
                continue;
            if (selected) unseenPaths_.remove(key);
            if (item.value("hidden").toBool() || item.value("dynamicHidden").toBool() ||
                hiddenTags_.contains(field(item, "tagId"))) {
                // Keep topological records intact. Visibility matters at occurrence level.
                if (isOccurrence(item) || item.value("kind") == "imagePlacement")
                    continue;
            }
            if (!occurrence) {
                if (!box.read(item) && item.value("kind") != "guidePoint" && item.value("kind") != "guideLine")
                    unsupported = true;
                continue;
            }
            if (++occurrences_ > 50000)
                throw std::runtime_error("model_too_large");
            const auto definition = field(item, "definitionId");
            const auto definitionRecord = definitions_.value(definition);
            auto childName = field(item, "name").trimmed();
            if (childName.isEmpty())
                childName = field(definitionRecord, "name").trimmed();
            if (childName.isEmpty())
                childName = id;
            if (punched.contains(id) || item.contains("punchHoleHostId")) {
                warn(childName, childPath, "Perçage d’occurrence à vérifier.", "Occurrence cutout needs review.");
                continue;
            }
            if (path.size() >= 64 || ancestors.contains(definition) || definitionRecord.isEmpty() ||
                !definitionRecord.value("dynamicAttributes").toArray().isEmpty() || item.contains("dynamicOptions") ||
                definitionRecord.value("behavior").toObject().value("alwaysFaceCamera").toBool()) {
                warn(childName, childPath, "Définition dynamique, manquante ou non prise en charge.",
                     "Dynamic, missing or unsupported definition.");
                continue;
            }
            if (!entities_.contains(definition))
                entities_.insert(definition, page("entities", definition));
            auto childAncestors = ancestors;
            childAncestors.append(definition);
            const auto material = field(item, "materialId");
            visit(entities_.value(definition), childPath, appendTransform(basis, item.value("transform").toArray()),
                  childName, material.isEmpty() ? paint : material, std::move(childAncestors), included || selected);
        }

        if (path.isEmpty()) {
            if (!box.empty() || unsupported)
                warn({}, {}, "Les pièces non groupées à la racine sont ignorées.", "Ungrouped items at the root are skipped.");
            return;
        }
        if (box.empty() && !unsupported)
            return;
        const auto dimensions = unsupported ? std::nullopt : box.dimensions(basis);
        if (!dimensions) {
            warn(name, path, "Géométrie directe sans panneau rectangulaire identifiable.",
                 "Direct geometry has no identifiable rectangular panel.");
            return;
        }
        QSet<QString> materialIds;
        if (!paint.isEmpty())
            materialIds.insert(paint);
        bool hasUnassignedFace = false;
        chargeVisits(box.faces.size());
        for (const auto &face : box.faces) {
            const auto front = field(face, "frontMaterialId");
            const auto back = field(face, "backMaterialId");
            if (!front.isEmpty())
                materialIds.insert(front);
            else if (paint.isEmpty())
                hasUnassignedFace = true;
            if (!back.isEmpty())
                materialIds.insert(back);
        }
        const auto materialId = materialIds.isEmpty() ? QString{} : *materialIds.constBegin();
        const auto material = materials_.value(materialId);
        if (materialIds.size() > 1 || (!materialIds.isEmpty() && (hasUnassignedFace || material.trimmed().isEmpty()))) {
            warn(name, path, "Matériau mixte, partiel ou introuvable.", "Mixed, partial or missing material reference.");
            return;
        }
        if (materialIds.isEmpty())
            warn(name, path, "Aucun matériau assigné.", "No material assigned.");
        const auto key = std::tuple{name, ancestors.last(), materialId, *dimensions};
        if (name.size() > reportLabelLimit || material.size() > reportLabelLimit ||
            materialId.size() > reportLabelLimit)
            throw std::runtime_error("report_too_large");
        auto [row, inserted] = grouped_.try_emplace(key, Row{name, material, *dimensions, {}, materialId});
        if (inserted)
            chargeReportText(name.size() + material.size() + materialId.size() + 64);
        const auto occurrencePath = pathText(path);
        chargeReportText(occurrencePath.size() + 4);
        row->second.paths.append(occurrencePath);
    }

    const Inspect &inspect_;
    bool french_;
    QJsonObject context_;
    QHash<QString, QJsonObject> definitions_;
    QHash<QString, QString> materials_;
    QHash<QString, Records> entities_;
    QSet<QString> hiddenTags_;
    QSet<QString> selectedPaths_, unseenPaths_;
    QStringList sortedPaths_;
    qsizetype occurrences_ = 0;
    qsizetype remainingVisits_ = recordLimit;
    qsizetype remainingReportText_ = reportTextLimit;
    qsizetype omittedWarnings_ = 0;
    std::map<std::tuple<QString, QString, QString, std::array<qint64, 3>>, Row> grouped_;
    Report report_;
};

QString cell(QString value) {
    const auto trimmed = value.trimmed();
    if ((!trimmed.isEmpty() && QStringLiteral("=+-@＝＋－＠").contains(trimmed.front())) ||
        value.startsWith('\t') || value.startsWith('\r') || value.startsWith('\n'))
        value.prepend(QChar('\''));
    return QChar('"') + value.replace(QStringLiteral("\""), QStringLiteral("\"\"")) + QChar('"');
}
}

Report generate(const Inspect &inspect, const QStringList &selection, bool french) {
    QList<QStringList> paths;
    for (const auto &id : selection)
        paths.append(QStringList{id});
    return Reader(inspect, french).run(paths, false);
}

Report generateForPaths(const Inspect &inspect, const QList<QStringList> &selection, bool french) {
    return Reader(inspect, french).run(selection, true);
}

QString dimension(qint64 value, bool french) {
    return QStringLiteral("%1%2%3").arg(value / 100).arg(QChar(french ? ',' : '.')).arg(value % 100, 2, 10, QChar('0'));
}

QStringList headers(bool french) {
    if (french)
        return {"Désignation", "Quantité", "Longueur (mm)", "Largeur (mm)", "Épaisseur (mm)", "Matériau", "Chemins d’occurrence"};
    return {"Designation", "Quantity", "Length (mm)", "Width (mm)", "Thickness (mm)", "Material", "Occurrence paths"};
}

bool writeCsv(QIODevice &output, const Report &report, bool french) {
    const auto write = [&](const QByteArray &line) { return output.write(line) == line.size(); };
    const QChar separator = french ? ';' : ',';
    auto headings = headers(french);
    for (auto &heading : headings)
        heading = cell(heading);
    if (!write(QByteArray("\xef\xbb\xbf") + headings.join(separator).toUtf8() + "\r\n"))
        return false;
    for (const auto &row : report.rows) {
        const auto paths = QJsonDocument(QJsonArray::fromStringList(row.paths)).toJson(QJsonDocument::Compact);
        const QStringList columns{cell(row.name), QString::number(row.paths.size()),
            dimension(row.dimensions[0], french), dimension(row.dimensions[1], french),
            dimension(row.dimensions[2], french), cell(row.material), cell(QString::fromUtf8(paths))};
        if (!write(columns.join(separator).toUtf8() + "\r\n"))
            return false;
    }
    return true;
}
}
