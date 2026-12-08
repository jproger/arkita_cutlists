#include "SheetLayout.h"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>

namespace cutlists {
namespace {

struct Space { Length x, y, length, width; };
struct WorkSheet {
    Sheet sheet;
    std::vector<Space> free;
};

struct Fit {
    size_t sheet, space;
    Length length, width, waste;
    bool rotated;
};

std::optional<Fit> findFit(const std::vector<WorkSheet> &sheets, Length length, Length width,
                           bool allowRotation) {
    std::optional<Fit> best;
    for (size_t s = 0; s < sheets.size(); ++s) {
        const auto &spaces = sheets[s].free;
        for (size_t f = 0; f < spaces.size(); ++f) {
            const auto consider = [&](Length l, Length w, bool rotated) {
                const auto &space = spaces[f];
                if (l > space.length || w > space.width) return;
                const auto waste = space.length * space.width - l * w;
                if (!best || waste < best->waste) best = Fit{s, f, l, w, waste, rotated};
            };
            consider(length, width, false);
            if (allowRotation && length != width) consider(width, length, true);
        }
    }
    return best;
}

void place(WorkSheet &sheet, const Fit &fit, Length kerf, qsizetype row, qsizetype occurrence) {
    auto &spaces = sheet.free;
    const auto space = spaces[fit.space];
    spaces.erase(spaces.begin() + static_cast<std::ptrdiff_t>(fit.space));
    sheet.sheet.pieces.push_back({row, occurrence, space.x, space.y, fit.length, fit.width, fit.rotated});
    // Two non-overlapping rectangles remain after straight, edge-to-edge cuts.
    const auto remainingLength = space.length - fit.length - kerf;
    const auto remainingWidth = space.width - fit.width - kerf;
    if (remainingLength >= remainingWidth) {
        if (remainingLength > 0) spaces.push_back({space.x + fit.length + kerf, space.y,
                                                   remainingLength, space.width});
        if (remainingWidth > 0) spaces.push_back({space.x, space.y + fit.width + kerf,
                                                  fit.length, remainingWidth});
    } else {
        if (remainingWidth > 0) spaces.push_back({space.x, space.y + fit.width + kerf,
                                                  space.length, remainingWidth});
        if (remainingLength > 0) spaces.push_back({space.x + fit.length + kerf, space.y,
                                                   remainingLength, fit.width});
    }
}
}

Layout planSheets(const Report &report, const Stock &stock) {
    constexpr Length maxStockDimension = 10'000'000; // 100 metres.
    if (stock.length <= 0 || stock.width <= 0 || stock.length > maxStockDimension ||
        stock.width > maxStockDimension || stock.kerf < 0 || stock.kerf > maxStockDimension ||
        stock.trim < 0 || stock.trim > maxStockDimension ||
        stock.length <= 2 * stock.trim || stock.width <= 2 * stock.trim)
        throw std::invalid_argument("invalid_stock");

    const Length usableLength = stock.length - 2 * stock.trim;
    const Length usableWidth = stock.width - 2 * stock.trim;
    std::map<std::tuple<QString, QString, Length>, std::vector<qsizetype>> groups;
    qsizetype count = 0;
    for (qsizetype i = 0; i < std::ssize(report.rows); ++i) {
        const auto &row = report.rows[i];
        count += row.paths.size();
        if (count > 3000) throw std::length_error("too_many_parts");
        groups[{row.material, row.materialId, row.dimensions[2]}].push_back(i);
    }

    Layout result;
    for (auto &[key, rows] : groups) {
        const auto &[material, materialId, thickness] = key;
        (void)materialId;
        std::stable_sort(rows.begin(), rows.end(), [&](qsizetype lhs, qsizetype rhs) {
            return report.rows[lhs].dimensions > report.rows[rhs].dimensions;
        });
        std::vector<WorkSheet> sheets;
        for (const auto i : rows) {
            const auto &row = report.rows[i];
            const auto [length, width, finishedThickness] = row.dimensions;
            (void)finishedThickness;
            const auto fits = [=](Length l, Length w) { return l > 0 && w > 0 && l <= usableLength && w <= usableWidth; };
            if (row.materialId.isEmpty() || (!fits(length, width) && !(stock.allowRotation && fits(width, length)))) {
                result.unplaced.emplace_back(i, row.paths.size());
                continue;
            }
            for (qsizetype occurrence = 0; occurrence < row.paths.size(); ++occurrence) {
                auto fit = findFit(sheets, length, width, stock.allowRotation);
                if (!fit) {
                    const bool rotate = !fits(length, width);
                    fit = Fit{sheets.size(), 0, rotate ? width : length, rotate ? length : width, 0, rotate};
                    sheets.push_back({{material, thickness, {}}, {{stock.trim, stock.trim, usableLength, usableWidth}}});
                }
                place(sheets[fit->sheet], *fit, stock.kerf, i, occurrence);
            }
        }
        for (auto &sheet : sheets)
            result.sheets.push_back(std::move(sheet.sheet));
    }
    return result;
}

} // namespace cutlists
