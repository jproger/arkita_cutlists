#pragma once

class QWidget;

namespace cutlists {
struct Report;
QWidget *sheetPreview(const Report &report, bool french);
}
