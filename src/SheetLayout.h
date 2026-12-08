#pragma once

#include "CutList.h"

#include <vector>

namespace cutlists {

using Length = qint64; // Hundredths of a millimetre.

struct Stock {
    Length length, width, kerf, trim;
    bool allowRotation;
};

struct Placement {
    qsizetype row, occurrence;
    Length x, y, length, width;
    bool rotated;
};

struct Sheet {
    QString material;
    Length thickness;
    std::vector<Placement> pieces;
};

struct Layout {
    std::vector<Sheet> sheets;
    std::vector<std::pair<qsizetype, qsizetype>> unplaced; // Row and quantity.
};

Layout planSheets(const Report &report, const Stock &stock);

} // namespace cutlists
