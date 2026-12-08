#pragma once
#include <QString>

class QWidget;

namespace cutlists {
struct Report;
QWidget *sheetPreview(const Report &report, bool french, const QString &source);
}
