#pragma once

#include "CutList.h"

class QWidget;

namespace cutlists {

QString chooseModel(bool french);
void showMessage(QWidget *parent, const QString &text, bool french);
void showReport(const Report &report, bool french);
bool saveCsv(const QString &path, const Report &report, bool french);

}
