#include "Preview.h"
#include "SheetPreview.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

namespace cutlists {
namespace {
QString tr(bool french, const char *fr, const char *en) {
    return QString::fromUtf8(french ? fr : en);
}

QString title(bool french) { return tr(french, "Fiche de débit", "Cut list"); }
}

void showMessage(QWidget *parent, const QString &text, bool french) {
    QMessageBox box(QMessageBox::Information, title(french), text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    box.addButton(tr(french, "Fermer", "Close"), QMessageBox::AcceptRole);
    box.exec();
}

QString chooseModel(bool french) {
    return QFileDialog::getOpenFileName(nullptr, tr(french, "Ouvrir un modèle Arkita", "Open an Arkita model"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        tr(french, "Modèle Arkita (*.arkt)", "Arkita model (*.arkt)"));
}

bool saveCsv(const QString &path, const Report &report, bool french) {
    if (QFileInfo(path).suffix().compare("csv", Qt::CaseInsensitive) != 0)
        return false;
    QSaveFile file(path);
    const auto bytes = csv(report, french);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

namespace {
void exportCsv(QDialog &preview, const Report &report, bool french) {
    QFileDialog picker(&preview, tr(french, "Exporter la fiche de débit", "Export cut list"),
                       QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                       tr(french, "Fichier CSV (*.csv)", "CSV file (*.csv)"));
    picker.selectFile(tr(french, "fiche-de-debit.csv", "cut-list.csv"));
    picker.setObjectName("arkita_cutlists_export_dialog");
    picker.setAcceptMode(QFileDialog::AcceptSave);
    picker.setDefaultSuffix("csv");
    picker.setLabelText(QFileDialog::Accept, tr(french, "Enregistrer", "Save"));
    picker.setLabelText(QFileDialog::Reject, tr(french, "Annuler", "Cancel"));
    if (picker.exec() != QDialog::Accepted || picker.selectedFiles().isEmpty())
        return;

    if (!saveCsv(picker.selectedFiles().first(), report, french)) {
        showMessage(&preview, tr(french, "Impossible d’enregistrer le fichier CSV.", "Could not save the CSV file."), french);
        return;
    }
    auto *status = preview.findChild<QLabel *>("arkita_cutlists_export_status");
    status->setText(tr(french, "Fichier CSV enregistré.", "CSV file saved."));
}

}

void showReport(const Report &report, bool french) {
    QDialog preview;
    preview.setObjectName("arkita_cutlists_preview");
    preview.setWindowTitle(title(french));
    preview.resize(1100, 670);
    auto *frame = new QVBoxLayout(&preview);
    auto *tabs = new QTabWidget(&preview);
    tabs->setObjectName("cutlists_tabs");
    frame->addWidget(tabs);
    auto *parts = new QWidget(tabs);
    tabs->addTab(parts, tr(french, "Pièces", "Parts"));
    tabs->addTab(sheetPreview(report, french), tr(french, "Plan de coupe", "Cutting plan"));
    auto *layout = new QVBoxLayout(parts);
    if (report.rows.empty())
        layout->addWidget(new QLabel(tr(french, "Aucun panneau à exporter.", "No panels to export.")));
    else {
        const auto headings = cutlists::headers(french);
        auto *table = new QTableWidget(int(report.rows.size()), int(headings.size()));
        table->setObjectName("arkita_cutlists_table");
        table->setHorizontalHeaderLabels(headings);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        table->horizontalHeader()->setStretchLastSection(true);
        for (int i = 0; i < table->rowCount(); ++i) {
            const auto &row = report.rows[size_t(i)];
            const QStringList values{row.name, QString::number(row.paths.size()),
                cutlists::dimension(row.dimensions[0], french), cutlists::dimension(row.dimensions[1], french),
                cutlists::dimension(row.dimensions[2], french), row.material, row.paths.join(", ")};
            for (int j = 0; j < values.size(); ++j)
                table->setItem(i, j, new QTableWidgetItem(values[j]));
        }
        layout->addWidget(table, 3);
    }
    if (!report.warnings.isEmpty()) {
        layout->addWidget(new QLabel(tr(french, "Pièces à vérifier", "Items to review")));
        auto *warnings = new QPlainTextEdit(report.warnings.join('\n'));
        warnings->setObjectName("arkita_cutlists_warnings");
        warnings->setReadOnly(true);
        layout->addWidget(warnings, 1);
    }
    auto *status = new QLabel;
    status->setObjectName("arkita_cutlists_export_status");
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox;
    auto *exportButton = buttons->addButton(tr(french, "Exporter le CSV…", "Export CSV…"), QDialogButtonBox::ActionRole);
    exportButton->setObjectName("arkita_cutlists_export");
    exportButton->setEnabled(!report.rows.empty());
    buttons->addButton(tr(french, "Fermer", "Close"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
    QObject::connect(exportButton, &QPushButton::clicked, &preview, [&] { exportCsv(preview, report, french); });
    layout->addWidget(buttons);
    preview.exec();
}

}
