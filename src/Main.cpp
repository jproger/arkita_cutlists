#include "Preview.h"
#include "WorkModel.h"
#include "JsonInput.h"
#include "ResourceLimits.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QLocale>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <zlib.h>
#ifdef Q_OS_WIN
#include <QThread>
#include <qt_windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <unistd.h>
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
    const QDeadlineTimer deadline(cutlists::requestTimeoutMs, Qt::PreciseTimer);
#ifdef Q_OS_WIN
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    const auto type = GetFileType(input);
    if (type != FILE_TYPE_PIPE && type != FILE_TYPE_DISK)
        throw std::runtime_error("invalid_request");
    const auto isEof = [](DWORD error) {
        return error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED || error == ERROR_HANDLE_EOF;
    };
#endif
    QByteArray bytes;
    char buffer[64 * 1024];
    for (;;) {
        const auto remaining = deadline.remainingTime();
        if (remaining <= 0) throw std::runtime_error("request_timeout");
#ifdef Q_OS_WIN
        DWORD available = sizeof(buffer);
        if (type == FILE_TYPE_PIPE) {
            if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) {
                if (isEof(GetLastError())) break;
                throw std::runtime_error("invalid_request");
            }
            if (available == 0) {
                QThread::msleep(static_cast<unsigned long>(std::min<qint64>(10, remaining)));
                continue;
            }
        }
        DWORD count = 0;
        if (!ReadFile(input, buffer, std::min<DWORD>(sizeof(buffer), available), &count, nullptr)) {
            if (isEof(GetLastError())) break;
            throw std::runtime_error("invalid_request");
        }
#else
        pollfd input{STDIN_FILENO, POLLIN, 0};
        const auto ready = poll(&input, 1, static_cast<int>(remaining));
        if (ready == 0) throw std::runtime_error("request_timeout");
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || !(input.revents & (POLLIN | POLLHUP)))
            throw std::runtime_error("invalid_request");
        const auto count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw std::runtime_error("invalid_request");
#endif
        if (deadline.hasExpired()) throw std::runtime_error("request_timeout");
        if (count == 0) break;
        if (qsizetype(count) > cutlists::inputByteLimit - bytes.size())
            throw std::runtime_error("file_too_large");
        bytes.append(buffer, qsizetype(count));
    }
    return cutlists::parseBoundedJson(bytes);
}

ArkitaRequest parseDrawing(const QJsonObject &request) {
    const auto language = request.value("language");
    const auto scope = request.value("scope");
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
            if (part.toStringView().size() > cutlists::occurrenceIdLimit)
                throw std::runtime_error("invalid_selection");
            auto id = part.toString();
            if (!cutlists::validOccurrenceId(id))
                throw std::runtime_error("invalid_selection");
            path.append(std::move(id));
        }
        result.selection.append(std::move(path));
    }
    return result;
}
}

int main(int argc, char **argv) {
    if (argc == 2 && std::strcmp(argv[1], "--zlib-version") == 0) {
        const auto *runtime = zlibVersion();
        std::printf("zlib provider %s; headers %s; runtime %s\n", CUTLISTS_ZLIB_PROVIDER, ZLIB_VERSION, runtime);
        return std::strcmp(ZLIB_VERSION, runtime) == 0 ? 0 : 1;
    }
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
    const auto arguments = app.arguments();
    if (!parser.parse(arguments))
        return fail(parser.errorText(), french, arguments.contains("--csv") ||
                    arguments.contains("--arkita-action") || arguments.contains("--arkita-request-v1"));
    const bool batch = parser.isSet(output);
    const bool fromCatalogue = parser.isSet(action);
    const bool fromArkita = parser.isSet(request) || fromCatalogue;
    const bool machine = batch || fromArkita;
    if (parser.isSet(language)) {
        const auto requested = parser.value(language);
        if (requested != "fr" && requested != "en")
            return fail(text(french, "Choisissez fr ou en.", "Choose fr or en."), french, machine);
        french = requested == "fr";
    }

    const auto files = parser.positionalArguments();
    if (fromArkita && (!files.isEmpty() || parser.isSet(language) || parser.isSet(selection) ||
                       (fromCatalogue && parser.isSet(request))))
        return fail(text(french, "La demande Arkita contient le plan, la langue et la sélection.",
                         "The Arkita request supplies the drawing, language and selection."), french, machine);
    if (files.size() > 1 || (batch && files.isEmpty() && !fromArkita))
        return fail(text(french, "Indiquez un seul fichier .arkt.", "Specify one .arkt file."), french, machine);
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
                return fail(text(french, "Sélectionnez un fichier .arkt.", "Select an .arkt file."), french, machine);
            path = QFileInfo(path).canonicalFilePath();
            if (path.isEmpty()) throw std::runtime_error("invalid_document");
            const cutlists::WorkModel model(path);
            report = cutlists::generate([&](const QJsonObject &query) { return model.inspect(query); },
                                       parser.values(selection), french);
        }
        if (!batch) {
            if (fromCatalogue) {
                std::fputs("{\"ready\":true}\n", stdout);
                std::fflush(stdout);
            }
            cutlists::showReport(report, french, path);
            return 0;
        }
        for (const auto &warning : report.warnings)
            std::fprintf(stderr, "%s\n", warning.toUtf8().constData());
        if (report.rows.empty())
            return fail(text(french, "Aucun panneau à exporter.", "No panels to export."), french, machine);
        const QFileInfo target(parser.value(output));
        if (!cutlists::saveCsv(target.absoluteFilePath(), report, french, path))
            return fail(text(french, "Impossible d’enregistrer le fichier CSV.", "Could not save the CSV file."), french, machine);
        return 0;
    } catch (const std::exception &error) {
        const QByteArrayView code(error.what());
        if (code == "request_timeout")
            return fail(text(french, "Le délai de lecture de la demande Arkita est dépassé.",
                             "Reading the Arkita request timed out."), french, machine);
        if (code == "report_too_large")
            return fail(text(french, "La fiche de débit contient trop de texte.",
                             "The cut list contains too much text."), french, machine);
        if (code == "json_structure_too_large")
            return fail(text(french, "Le document dépasse les limites de structure JSON.",
                             "The document exceeds the JSON structure limits."), french, machine);
        if (code == "geometry_reference_limit")
            return fail(text(french, "Le document contient des références géométriques hors limites.",
                             "The document exceeds the geometry reference limits."), french, machine);
        if (code == "invalid_request" || code == "invalid_selection")
            return fail(text(french, "La demande Cutlists ou la sélection est invalide.",
                             "The Cutlists request or selection is invalid."), french, machine);
        if (code == "unsupported_document")
            return fail(text(french, "Cette version du fichier .arkt n’est pas prise en charge.",
                             "This .arkt file version is unsupported."), french, machine);
        if (code == "file_too_large" || code == "model_too_large")
            return fail(text(french, "Le modèle est trop volumineux.",
                             "The model is too large."), french, machine);
        return fail(text(french, "Impossible de lire le modèle .arkt.",
                         "Could not read the .arkt model."), french, machine);
    }
}
