#include "Preview.h"
#include "WorkModel.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QLocale>
#include <cstdio>
#include <stdexcept>

namespace {
QString text(bool french, const char *fr, const char *en) {
    return QString::fromUtf8(french ? fr : en);
}

int fail(const QString &message, bool french, bool batch) {
    if (batch)
        std::fprintf(stderr, "%s\n", message.toUtf8().constData());
    else
        cutlists::showMessage(nullptr, message, french);
    return 1;
}
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("Arkita Cutlists");
    app.setQuitOnLastWindowClosed(false);
    bool french = QLocale::system().language() == QLocale::French;
    QCommandLineParser parser;
    parser.setApplicationDescription(text(french, "Générer une fiche de débit depuis un modèle Arkita enregistré.",
                                           "Generate a cut list from a saved Arkita model."));
    parser.addPositionalArgument("model", text(french, "Fichier .arkt enregistré.", "Saved .arkt file."));
    const QCommandLineOption language("lang", text(french, "Langue de la fiche.", "Report language."), "fr|en");
    const QCommandLineOption selection("entity", text(french, "Identifiant d’une occurrence à la racine (répétable).",
                                                      "Root occurrence ID (repeatable)."), "id");
    const QCommandLineOption output("csv", text(french, "Exporter directement vers un fichier CSV.",
                                                "Export directly to a CSV file."), "path");
    parser.addOptions({language, selection, output});
    if (!parser.parse(app.arguments()))
        return fail(parser.errorText(), french, app.arguments().contains("--csv"));
    const bool batch = parser.isSet(output);
    if (parser.isSet(language)) {
        const auto requested = parser.value(language);
        if (requested != "fr" && requested != "en")
            return fail(text(french, "Choisissez fr ou en.", "Choose fr or en."), french, batch);
        french = requested == "fr";
    }

    const auto files = parser.positionalArguments();
    if (files.size() > 1 || (batch && files.isEmpty()))
        return fail(text(french, "Indiquez un seul fichier .arkt.", "Specify one .arkt file."), french, batch);
    const auto path = files.isEmpty() ? cutlists::chooseModel(french) : files.first();
    if (path.isEmpty())
        return 0;
    if (QFileInfo(path).suffix().compare("arkt", Qt::CaseInsensitive) != 0)
        return fail(text(french, "Sélectionnez un fichier .arkt.", "Select an .arkt file."), french, batch);
    try {
        const cutlists::WorkModel model(path);
        const auto report = cutlists::generate([&](const QJsonObject &query) { return model.inspect(query); },
                                               parser.values(selection), french);
        if (!batch) {
            cutlists::showReport(report, french);
            return 0;
        }
        for (const auto &warning : report.warnings)
            std::fprintf(stderr, "%s\n", warning.toUtf8().constData());
        if (report.rows.empty())
            return fail(text(french, "Aucun panneau à exporter.", "No panels to export."), french, batch);
        const QFileInfo target(parser.value(output));
        const auto source = QFileInfo(path).canonicalFilePath();
        if (target.canonicalFilePath().compare(source, Qt::CaseInsensitive) == 0 ||
            !cutlists::saveCsv(target.absoluteFilePath(), report, french))
            return fail(text(french, "Impossible d’enregistrer le fichier CSV.", "Could not save the CSV file."), french, batch);
        return 0;
    } catch (const std::exception &error) {
        const QByteArrayView code(error.what());
        if (code == "unsupported_document")
            return fail(text(french, "Cette version du fichier .arkt n’est pas prise en charge.",
                             "This .arkt file version is unsupported."), french, batch);
        if (code == "file_too_large" || code == "model_too_large")
            return fail(text(french, "Le modèle est trop volumineux.",
                             "The model is too large."), french, batch);
        return fail(text(french, "Impossible de lire le modèle .arkt.",
                         "Could not read the .arkt model."), french, batch);
    }
}
