#include "SheetPreview.h"
#include "SheetLayout.h"
#include "Export.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cutlists {
namespace {

QString localized(bool french, const char *fr, const char *en) {
    return QString::fromUtf8(french ? fr : en);
}

QString reference(const Placement &piece) {
    return QStringLiteral("%1.%2").arg(piece.row + 1).arg(piece.occurrence + 1);
}

QString title(const Sheet &sheet, const Stock &stock, qsizetype index, bool french) {
    return localized(french, "Panneau %1 · %2 · %3 × %4 × %5 mm", "Sheet %1 · %2 · %3 × %4 × %5 mm")
        .arg(index + 1).arg(sheet.material, dimension(stock.length, french), dimension(stock.width, french),
                            dimension(sheet.thickness, french));
}

void drawSheet(QPainter &painter, QRectF area, const Sheet &sheet, const Stock &stock) {
    if (area.isEmpty()) return;
    const auto scale = std::min(area.width() / stock.length, area.height() / stock.width);
    const QSizeF size(stock.length * scale, stock.width * scale);
    const QRectF board(area.center() - QPointF(size.width() / 2, size.height() / 2), size);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor("#405467"));
    painter.setBrush(QColor("#f4f1e9"));
    painter.drawRect(board);
    if (stock.trim) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor("#747b82"), 1, Qt::DashLine));
        const auto margin = stock.trim * scale;
        painter.drawRect(board.adjusted(margin, margin, -margin, -margin));
    }
    for (const auto &piece : sheet.pieces) {
        const QRectF part(board.left() + piece.x * scale, board.top() + piece.y * scale,
                          piece.length * scale, piece.width * scale);
        painter.setBrush(QColor::fromHsl(int(piece.row % 28) * 47 % 360, 95, 217));
        painter.setPen(QColor("#405467"));
        painter.drawRect(part);
        const auto label = reference(piece);
        const auto metrics = painter.fontMetrics();
        if (part.width() >= metrics.horizontalAdvance(label) + 6 && part.height() >= metrics.height() + 4)
            painter.drawText(part, Qt::AlignCenter, label);
    }
}

class Diagram final : public QWidget {
public:
    using QWidget::QWidget;
    const Sheet *sheet = nullptr;
    Stock stock{};
protected:
    void paintEvent(QPaintEvent *) override {
        if (!sheet) return;
        QPainter painter(this);
        drawSheet(painter, rect().adjusted(10, 10, -10, -10), *sheet, stock);
    }
};

class Preview final : public QWidget {
public:
    Preview(const Report &report, bool french, QString source)
        : report_(report), french_(french), source_(std::move(source)) {
        auto *root = new QVBoxLayout(this);
        auto *settings = new QGroupBox(localized(french, "Panneau brut", "Stock sheet"), this);
        auto *form = new QFormLayout(settings);
        length_ = measure(form, "stock_length", localized(french, "Longueur", "Length"), 2440, 1, 100000);
        width_ = measure(form, "stock_width", localized(french, "Largeur", "Width"), 1220, 1, 100000);
        kerf_ = measure(form, "saw_kerf", localized(french, "Trait de scie", "Saw kerf"), 3, 0, 100);
        trim_ = measure(form, "edge_trim", localized(french, "Marge sur chaque bord", "Trim per edge"), 0, 0, 10000);
        rotation_ = new QCheckBox(localized(french, "Autoriser la rotation à 90° si le fil le permet",
                                           "Allow 90° rotation when grain permits"));
        rotation_->setObjectName("allow_rotation");
        form->addRow(rotation_);
        auto *calculate = new QPushButton(localized(french, "Calculer", "Calculate"));
        calculate->setObjectName("calculate_cutting_plan");
        calculate->setEnabled(!report.rows.empty());
        form->addRow(calculate);
        root->addWidget(settings);
        auto *actions = new QHBoxLayout;
        sheet_ = new QComboBox;
        sheet_->setObjectName("sheet_selector");
        sheet_->setAccessibleName(localized(french, "Panneau calculé", "Calculated sheet"));
        actions->addWidget(sheet_, 1);
        pdf_ = new QPushButton(localized(french, "Exporter le PDF…", "Export PDF…"));
        pdf_->setObjectName("export_cutting_plan");
        actions->addWidget(pdf_);
        root->addLayout(actions);
        status_ = new QLabel;
        status_->setObjectName("cutting_plan_status");
        status_->setTextFormat(Qt::PlainText);
        status_->setWordWrap(true);
        root->addWidget(status_);
        auto *split = new QSplitter(Qt::Horizontal);
        diagram_ = new Diagram;
        diagram_->setMinimumSize(250, 160);
        split->addWidget(diagram_);
        details_ = new QTableWidget(0, 3);
        details_->setObjectName("sheet_parts");
        details_->setHorizontalHeaderLabels({localized(french, "Repère", "Reference"),
            localized(french, "Pièce", "Part"), localized(french, "Dimensions (mm)", "Dimensions (mm)")});
        details_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        split->addWidget(details_);
        split->setStretchFactor(0, 2);
        split->setStretchFactor(1, 1);
        root->addWidget(split, 1);

        connect(calculate, &QPushButton::clicked, this, [this] { calculatePlan(); });
        connect(sheet_, &QComboBox::currentIndexChanged, this, [this] { displaySheet(); });
        connect(pdf_, &QPushButton::clicked, this, [this] { savePdf(); });
        for (auto *input : {length_, width_, kerf_, trim_})
            connect(input, &QDoubleSpinBox::valueChanged, this, [this] { invalidate(); });
        connect(rotation_, &QCheckBox::toggled, this, [this] { invalidate(); });
        invalidate();
    }

private:
    QDoubleSpinBox *measure(QFormLayout *layout, const char *name, const QString &label, double value,
                            double minimum, double maximum) {
        auto *field = new QDoubleSpinBox;
        field->setObjectName(name);
        field->setLocale(QLocale(french_ ? QLocale::French : QLocale::English));
        field->setDecimals(2);
        field->setRange(minimum, maximum);
        field->setValue(value);
        field->setSuffix(" mm");
        layout->addRow(label, field);
        return field;
    }

    void invalidate() {
        diagram_->sheet = nullptr;
        plan_ = {};
        sheet_->clear();
        pdf_->setEnabled(false);
        displaySheet();
        status_->setToolTip({});
        status_->setText(localized(french_, "Choisissez les dimensions du panneau et calculez le plan de coupe.",
                                    "Set the stock dimensions and calculate the cutting plan."));
    }

    void calculatePlan() {
        invalidate();
        const auto units = [](QDoubleSpinBox *field) { return Length(std::llround(field->value() * 100)); };
        stock_ = {units(length_), units(width_), units(kerf_), units(trim_), rotation_->isChecked()};
        try {
            plan_ = planSheets(report_, stock_);
        } catch (const std::invalid_argument &) {
            status_->setText(localized(french_, "Les marges occupent toute la surface du panneau.",
                                        "The margins take up the entire sheet."));
            return;
        } catch (const std::length_error &) {
            status_->setText(localized(french_, "Sélectionnez jusqu’à 3 000 pièces par calcul.",
                                        "Select up to 3,000 parts per cutting plan."));
            return;
        }
        {
            const QSignalBlocker block(sheet_);
            for (qsizetype i = 0; i < std::ssize(plan_.sheets); ++i)
                sheet_->addItem(title(plan_.sheets[i], stock_, i, french_));
        }
        QStringList unplaced;
        qsizetype quantity = 0;
        for (const auto &[row, count] : plan_.unplaced) {
            quantity += count;
            unplaced.append(QStringLiteral("%1 × %2").arg(count).arg(report_.rows[row].name));
        }
        const auto summary = localized(french_, "Panneaux bruts : %1 · Pièces non placées : %2",
                                         "Stock sheets: %1 · Unplaced parts: %2")
            .arg(plan_.sheets.size()).arg(quantity);
        status_->setText(unplaced.isEmpty() ? summary : summary + '\n' +
            localized(french_, "Vérifiez les dimensions ou le matériau des pièces : ", "Check dimensions or materials for: ") +
            unplaced.mid(0, 8).join(", ") + (unplaced.size() > 8 ? QStringLiteral("…") : QString{}));
        status_->setToolTip(unplaced.mid(0, warningLimit).join('\n').toHtmlEscaped().replace("\n", "<br>"));
        pdf_->setEnabled(!plan_.sheets.empty());
        displaySheet();
    }

    void displaySheet() {
        diagram_->stock = stock_;
        const auto index = sheet_->currentIndex();
        diagram_->sheet = index < 0 ? nullptr : &plan_.sheets[index];
        diagram_->update();
        details_->setRowCount(0);
        if (!diagram_->sheet) return;
        const auto &pieces = diagram_->sheet->pieces;
        details_->setRowCount(int(pieces.size()));
        for (int i = 0; i < details_->rowCount(); ++i) {
            const auto &piece = pieces[i];
            details_->setItem(i, 0, new QTableWidgetItem(reference(piece)));
            details_->setItem(i, 1, new QTableWidgetItem(report_.rows[piece.row].name));
            details_->setItem(i, 2, new QTableWidgetItem(
                dimension(piece.length, french_) + QStringLiteral(" × ") + dimension(piece.width, french_)));
        }
        details_->resizeColumnsToContents();
    }

    void savePdf() {
        QFileDialog dialog(this, localized(french_, "Exporter le plan de coupe", "Export cutting plan"));
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setNameFilter(localized(french_, "Fichier PDF (*.pdf)", "PDF file (*.pdf)"));
        dialog.setDefaultSuffix("pdf");
        dialog.selectFile(localized(french_, "plan-de-coupe.pdf", "cutting-plan.pdf"));
        if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
        if (!saveExport(dialog.selectedFiles().first(), source_, u"pdf", [this](BoundedOutput &output) {
                return writePdf(output);
            }))
            status_->setText(localized(french_,
                "Choisissez un fichier .pdf distinct du plan ouvert et respectez les limites d’export.",
                "Choose a .pdf file distinct from the open drawing and within the export limits."));
    }

    bool writePdf(BoundedOutput &output) const {
        if (std::ssize(plan_.sheets) > pdfPageLimit) return false;
        QPdfWriter pdf(&output);
        pdf.setTitle(localized(french_, "Plan de coupe", "Cutting plan"));
        pdf.setResolution(96);
        pdf.setPageOrientation(QPageLayout::Landscape);
        QPainter painter;
        if (!painter.begin(&pdf)) return false;
        const auto page = pdf.pageLayout().paintRectPixels(pdf.resolution());
        const QRectF bounds(0, 0, page.width(), page.height());
        auto font = painter.font();
        font.setPointSize(10);
        painter.setFont(font);
        int pages = 1;
        const auto nextPage = [&] { return !output.failed() && pages++ < pdfPageLimit && pdf.newPage(); };
        for (qsizetype i = 0; i < std::ssize(plan_.sheets); ++i) {
            if (i > 0 && !nextPage()) return false;
            const auto &sheet = plan_.sheets[i];
            painter.setPen(Qt::black);
            painter.drawText(bounds.adjusted(0, 0, 0, -bounds.height() + 25), Qt::AlignLeft, title(sheet, stock_, i, french_));
            painter.drawText(bounds.adjusted(0, 24, 0, -bounds.height() + 48), Qt::AlignLeft,
                localized(french_, "Trait de scie : %1 mm · Marge : %2 mm", "Kerf: %1 mm · Trim: %2 mm")
                    .arg(dimension(stock_.kerf, french_), dimension(stock_.trim, french_)));
            const qsizetype maxLines = qsizetype((bounds.height() - 70) / 17);
            if (maxLines < 1) return false;
            drawSheet(painter, bounds.adjusted(0, 55, -bounds.width() * 0.4, -15), sheet, stock_);
            painter.setPen(Qt::black);
            for (qsizetype pieceIndex = 0; pieceIndex < std::ssize(sheet.pieces); ++pieceIndex) {
                if (pieceIndex > 0 && pieceIndex % maxLines == 0) {
                    if (!nextPage()) return false;
                    painter.drawText(QPointF(0, 16), title(sheet, stock_, i, french_));
                }
                const auto &piece = sheet.pieces[pieceIndex];
                const auto x = pieceIndex < maxLines ? bounds.width() * 0.63 : 0;
                const auto y = 65 + (pieceIndex % maxLines) * 17;
                const auto description = QStringLiteral("%1  %2 × %3  %4")
                    .arg(reference(piece), dimension(piece.length, french_), dimension(piece.width, french_),
                         report_.rows[piece.row].name.simplified());
                painter.drawText(QPointF(x, y), painter.fontMetrics().elidedText(description, Qt::ElideRight,
                    int(bounds.width() - x)));
            }
        }
        QStringList exceptions;
        for (const auto &[row, quantity] : plan_.unplaced)
            exceptions.append(QStringLiteral("%1 × %2").arg(quantity).arg(report_.rows[row].name));
        exceptions.append(report_.warnings);
        for (qsizetype i = 0; i < exceptions.size(); ++i) {
            const auto perPage = qsizetype((bounds.height() - 70) / 18);
            if (perPage < 1) return false;
            if (i % perPage == 0) {
                if (!nextPage()) return false;
                painter.setPen(Qt::black);
                painter.drawText(QPointF(0, 20), localized(french_, "Pièces non placées et points à vérifier",
                                                            "Unplaced parts and items to review"));
            }
            painter.drawText(QPointF(0, 48 + (i % perPage) * 18),
                painter.fontMetrics().elidedText(exceptions[i].simplified(), Qt::ElideRight, int(bounds.width())));
        }
        return painter.end();
    }

    const Report &report_;
    bool french_;
    const QString source_;
    Stock stock_{};
    Layout plan_;
    QDoubleSpinBox *length_, *width_, *kerf_, *trim_;
    QCheckBox *rotation_;
    QComboBox *sheet_;
    QPushButton *pdf_;
    QLabel *status_;
    Diagram *diagram_;
    QTableWidget *details_;
};

}

QWidget *sheetPreview(const Report &report, bool french, const QString &source) {
    return new Preview(report, french, source);
}

} // namespace cutlists
