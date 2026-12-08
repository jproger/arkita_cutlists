#include "Preview.h"
#include "WorkModel.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocale>
#include <cstdio>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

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

struct ArkitaRequest {
    bool french;
    QJsonObject document;
    QList<QStringList> selection;
};

QJsonObject readJsonInput() {
    constexpr qsizetype maxBytes = 64 * 1024 * 1024;
#ifdef Q_OS_WIN
    if (_setmode(_fileno(stdin), _O_BINARY) == -1)
        throw std::runtime_error("invalid_request");
#endif
    QByteArray bytes;
    char buffer[64 * 1024];
    while (const auto count = std::fread(buffer, 1, sizeof(buffer), stdin)) {
        if (count > size_t(maxBytes - bytes.size()))
            throw std::runtime_error("file_too_large");
        bytes.append(buffer, qsizetype(count));
    }
    if (std::ferror(stdin)) throw std::runtime_error("invalid_request");
    return QJsonDocument::fromJson(bytes).object();
}

ArkitaRequest parseDrawing(const QJsonObject &request) {
    const auto language = request.value("language").toString();
    const auto scope = request.value("scope").toString();
    const auto paths = request.value("occurrencePaths");
    if (request.size() != 5 || request.value("schemaVersion") != QJsonValue(1) ||
        (language != "fr" && language != "en") || (scope != "drawing" && scope != "selection") ||
        !request.value("document").isObject() || !paths.isArray())
        throw std::runtime_error("invalid_request");

    const auto occurrences = paths.toArray();
    if (occurrences.isEmpty() != (scope == "drawing") || occurrences.size() > 512)
        throw std::runtime_error("invalid_selection");
    ArkitaRequest result{language == "fr", request.value("document").toObject(), {}};
    for (const auto &raw : occurrences) {
        const auto parts = raw.toArray();
        if (parts.isEmpty() || parts.size() > 64)
            throw std::runtime_error("invalid_selection");
        QStringList path;
        for (const auto &part : parts) {
            auto id = part.toString();
            if (id.isEmpty() || id.size() > 160 || id.contains(u'/'))
                throw std::runtime_error("invalid_selection");
            path.append(std::move(id));
        }
        result.selection.append(std::move(path));
    }
    return result;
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
    const QCommandLineOption request("arkita-request-v1", text(french, "Lire une demande Arkita sur stdin.",
                                                             "Read an Arkita request from stdin."));
    const QCommandLineOption action("arkita-action", text(french, "Lancer une action du catalogue.",
                                                          "Run a catalogue action."), "id");
    parser.addOptions({language, selection, output, request, action});
    if (!parser.parse(app.arguments()))
        return fail(parser.errorText(), french, app.arguments().contains("--csv"));
    const bool batch = parser.isSet(output);
    const bool reportToHost = parser.isSet(action);
    if (parser.isSet(language)) {
        const auto requested = parser.value(language);
        if (requested != "fr" && requested != "en")
            return fail(text(french, "Choisissez fr ou en.", "Choose fr or en."), french, batch || reportToHost);
        french = requested == "fr";
    }

    const auto files = parser.positionalArguments();
    const bool fromCatalogue = reportToHost;
    const bool fromArkita = parser.isSet(request) || fromCatalogue;
    if (fromArkita && (!files.isEmpty() || parser.isSet(language) || parser.isSet(selection) ||
                       (fromCatalogue && parser.isSet(request))))
        return fail(text(french, "La demande Arkita contient le plan, la langue et la sélection.",
                         "The Arkita request supplies the drawing, language and selection."), french, batch || reportToHost);
    if (files.size() > 1 || (batch && files.isEmpty() && !fromArkita))
        return fail(text(french, "Indiquez un seul fichier .arkt.", "Specify one .arkt file."), french, batch || reportToHost);
    try {
        QString path;
        cutlists::Report report;
        if (fromArkita) {
            const auto input = readJsonInput();
            if (fromCatalogue && (parser.value(action) != "cut-list" || input.value("version") != QJsonValue(1) ||
                                  input.value("action") != "cut-list" || input.value("phase") != "open" ||
                                  !input.value("drawing").isObject()))
                throw std::runtime_error("invalid_request");
            const auto payload = parseDrawing(fromCatalogue ? input.value("drawing").toObject() : input);
            french = payload.french;
            const cutlists::WorkModel model(payload.document);
            report = cutlists::generateForPaths([&](const QJsonObject &query) { return model.inspect(query); },
                                                payload.selection, french);
        } else {
            path = files.isEmpty() ? cutlists::chooseModel(french) : files.first();
            if (path.isEmpty()) return 0;
            if (QFileInfo(path).suffix().compare("arkt", Qt::CaseInsensitive) != 0)
                return fail(text(french, "Sélectionnez un fichier .arkt.", "Select an .arkt file."), french, batch || reportToHost);
            const cutlists::WorkModel model(path);
            report = cutlists::generate([&](const QJsonObject &query) { return model.inspect(query); },
                                       parser.values(selection), french);
        }
        if (!batch) {
            if (fromCatalogue) {
                std::fputs("{\"ready\":true}\n", stdout);
                std::fflush(stdout);
            }
            cutlists::showReport(report, french);
            return 0;
        }
        for (const auto &warning : report.warnings)
            std::fprintf(stderr, "%s\n", warning.toUtf8().constData());
        if (report.rows.empty())
            return fail(text(french, "Aucun panneau à exporter.", "No panels to export."), french, batch || reportToHost);
        const QFileInfo target(parser.value(output));
        if ((!path.isEmpty() && target.canonicalFilePath().compare(QFileInfo(path).canonicalFilePath(), Qt::CaseInsensitive) == 0) ||
            !cutlists::saveCsv(target.absoluteFilePath(), report, french))
            return fail(text(french, "Impossible d’enregistrer le fichier CSV.", "Could not save the CSV file."), french, batch || reportToHost);
        return 0;
    } catch (const std::exception &error) {
        const QByteArrayView code(error.what());
        if (code == "invalid_request" || code == "invalid_selection")
            return fail(text(french, "La demande Cutlists ou la sélection est invalide.",
                             "The Cutlists request or selection is invalid."), french, batch || reportToHost);
        if (code == "unsupported_document")
            return fail(text(french, "Cette version du fichier .arkt n’est pas prise en charge.",
                             "This .arkt file version is unsupported."), french, batch || reportToHost);
        if (code == "file_too_large" || code == "model_too_large")
            return fail(text(french, "Le modèle est trop volumineux.",
                             "The model is too large."), french, batch || reportToHost);
        return fail(text(french, "Impossible de lire le modèle .arkt.",
                         "Could not read the .arkt model."), french, batch || reportToHost);
    }
}
