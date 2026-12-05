#include "CutList.h"
#include "arkita-extension-v1.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>
#include <exception>
#include <stdexcept>

namespace {
const ArkitaExtensionHostV1 *host = nullptr;
bool french = true;

QString tr(const char *fr, const char *en) {
    return QString::fromUtf8(french ? fr : en);
}

QString title() { return tr("Fiche de débit", "Cut list"); }

bool useFrench() {
    const auto override = qEnvironmentVariable("ARCHITA_RECOVERY_DIR");
    const auto profile = override.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : override;
    const QSettings settings(QDir(profile).filePath("interface.ini"), QSettings::IniFormat);
    return settings.value("language", "fr").toString() == "fr";
}

void message(QWidget *parent, const QString &text) {
    QMessageBox box(QMessageBox::Information, title(), text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    box.addButton(tr("Fermer", "Close"), QMessageBox::AcceptRole);
    box.exec();
}

QJsonObject inspect(const QJsonObject &query) {
    const auto request = QJsonDocument(query).toJson(QJsonDocument::Compact);
    QJsonObject result;
    host->inspect_model(host->context, request.constData(), &result,
        [](void *output, const char *json, int) {
            const auto response = QJsonDocument::fromJson(QByteArray(json));
            if (!response.isObject())
                return 0;
            *static_cast<QJsonObject *>(output) = response.object();
            return 1;
        });
    return result;
}

QStringList selection() {
    QStringList ids;
    const auto count = host->selection_count(host->context);
    for (size_t i = 0; i < count; ++i) {
        const auto size = host->selection_entity_id(host->context, i, nullptr, 0);
        if (!size)
            throw std::runtime_error("invalid_selection");
        QByteArray buffer(qsizetype(size), '\0');
        if (host->selection_entity_id(host->context, i, buffer.data(), size) != size)
            throw std::runtime_error("invalid_selection");
        ids.append(QString::fromUtf8(buffer.constData()));
    }
    return ids;
}

void exportCsv(QDialog &preview, const cutlists::Report &report) {
    QFileDialog picker(&preview, tr("Exporter la fiche de débit", "Export cut list"),
                       QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                       tr("Fichier CSV (*.csv)", "CSV file (*.csv)"));
    picker.selectFile(tr("fiche-de-debit.csv", "cut-list.csv"));
    picker.setObjectName("arkita_cutlists_export_dialog");
    picker.setAcceptMode(QFileDialog::AcceptSave);
    picker.setDefaultSuffix("csv");
    picker.setLabelText(QFileDialog::Accept, tr("Enregistrer", "Save"));
    picker.setLabelText(QFileDialog::Reject, tr("Annuler", "Cancel"));
    if (picker.exec() != QDialog::Accepted || picker.selectedFiles().isEmpty())
        return;

    QSaveFile file(picker.selectedFiles().first());
    const auto bytes = cutlists::csv(report, french);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        message(&preview, tr("Impossible d’enregistrer le fichier CSV.", "Could not save the CSV file."));
        return;
    }
    auto *status = preview.findChild<QLabel *>("arkita_cutlists_export_status");
    status->setText(tr("Fichier CSV enregistré.", "CSV file saved."));
}

void showReport(QWidget *parent, const cutlists::Report &report) {
    QDialog preview(parent);
    preview.setObjectName("arkita_cutlists_preview");
    preview.setWindowTitle(title());
    preview.resize(850, 490);
    auto *layout = new QVBoxLayout(&preview);
    if (report.rows.empty())
        layout->addWidget(new QLabel(tr("Aucun panneau à exporter.", "No panels to export.")));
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
        layout->addWidget(new QLabel(tr("Pièces à vérifier", "Items to review")));
        auto *warnings = new QPlainTextEdit(report.warnings.join('\n'));
        warnings->setObjectName("arkita_cutlists_warnings");
        warnings->setReadOnly(true);
        layout->addWidget(warnings, 1);
    }
    auto *status = new QLabel;
    status->setObjectName("arkita_cutlists_export_status");
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox;
    auto *exportButton = buttons->addButton(tr("Exporter le CSV…", "Export CSV…"), QDialogButtonBox::ActionRole);
    exportButton->setObjectName("arkita_cutlists_export");
    exportButton->setEnabled(!report.rows.empty());
    buttons->addButton(tr("Fermer", "Close"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
    QObject::connect(exportButton, &QPushButton::clicked, &preview, [&] { exportCsv(preview, report); });
    layout->addWidget(buttons);
    preview.exec();
}

void run(void *) {
    auto *parent = QApplication::activeWindow();
    try {
        showReport(parent, cutlists::generate(inspect, selection(), french));
    } catch (const std::exception &error) {
        const QByteArrayView code(error.what());
        if (code == "document_not_found")
            message(parent, tr("Ouvrez un modèle pour générer la fiche de débit.", "Open a model to generate a cut list."));
        else if (code == "edit_context")
            message(parent, tr("Quittez l’édition du composant pour générer la fiche de débit.",
                               "Exit component editing to generate the cut list."));
        else if (code == "model_too_large")
            message(parent, tr("Sélectionnez un meuble ou un ensemble moins volumineux.",
                               "Select a piece of furniture or a smaller assembly."));
        else
            message(parent, tr("Impossible de lire le modèle. Relancez la génération de la fiche de débit.",
                               "Could not read the model. Generate the cut list again."));
    }
}

int activate(const ArkitaExtensionHostV1 *api) {
    if (!api || api->abi_version != ARKITA_EXTENSION_ABI_V1)
        return 0;
    french = useFrench();
    const auto label = tr("Générer la fiche de débit…", "Generate cut list…").toUtf8();
    if (!api->add_action(api->context, label.constData(), run, nullptr))
        return 0;
    host = api;
    return 1;
}

void deactivate() { host = nullptr; }

const ArkitaExtensionV1 extension{ARKITA_EXTENSION_ABI_V1, "arkita.cutlists", "Arkita Cutlists", activate, deactivate};
}

const ArkitaExtensionV1 *arkita_extension_v1() { return &extension; }
