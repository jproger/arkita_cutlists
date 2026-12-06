#include "Preview.h"
#include "WorkModel.h"

#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

static void require(bool ok, const char *description) {
    if (!ok)
        qFatal("%s", description);
}

static QByteArray readFile(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Could not read test file");
    return file.readAll();
}

static QByteArray runExe(const QString &exe, const QStringList &arguments, int expectedExit, const QByteArray &input = {}) {
    QProcess process;
    process.start(exe, arguments);
    require(process.waitForStarted(), "Cutlists EXE did not start");
    if (!input.isEmpty()) require(process.write(input) == input.size(), "Could not send request to Cutlists");
    process.closeWriteChannel();
    require(process.waitForFinished(8000), "Cutlists EXE did not finish");
    const auto diagnostics = process.readAllStandardError();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != expectedExit)
        qFatal("Unexpected Cutlists EXE exit %d: %s", process.exitCode(), diagnostics.constData());
    return diagnostics;
}

static void testPreview(const cutlists::Report &report, const QString &path, bool french) {
    QTimer::singleShot(0, [&] {
        auto *preview = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        require(preview && preview->objectName() == "arkita_cutlists_preview", "Missing cut list preview");
        require(preview->windowTitle() == (french ? "Fiche de débit" : "Cut list"), "Incorrect preview language");
        const auto *table = preview->findChild<QTableWidget *>("arkita_cutlists_table");
        require(table && table->rowCount() == 3, "Expected grouped shelves, scaled shelf and side");
        require(table->item(0, 0)->text() == "Côté" && table->item(0, 2)->text() == (french ? "900,00" : "900.00"),
                "Incorrect rotated panel");
        require(table->item(1, 0)->text() == "Tablette" && table->item(1, 1)->text() == (french ? "2" : "4"),
                "Incorrect quantity or hidden occurrence included");
        require(table->item(2, 2)->text() == (french ? "750,00" : "750.00") &&
                table->item(2, 4)->text() == (french ? "18,00" : "18.00"), "Incorrect scaled dimensions");
        const auto *warnings = preview->findChild<QPlainTextEdit *>("arkita_cutlists_warnings");
        require(warnings && warnings->toPlainText().contains(french ? "Matériau mixte" : "Mixed, partial"),
                "Mixed material parent and face were not reported");
        QTimer::singleShot(0, [&] {
            auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            require(picker && picker->objectName() == "arkita_cutlists_export_dialog", "CSV dialog missing");
            picker->selectFile(path);
            QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
        });
        preview->findChild<QPushButton *>("arkita_cutlists_export")->click();
        preview->accept();
    });
    cutlists::showReport(report, french);
}

int main(int argc, char **argv) {
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &message) {
        if (type >= QtWarningMsg)
            std::fprintf(stderr, "%s\n", message.toUtf8().constData());
    });
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    require(app.arguments().size() == 3, "Expected the EXE and reference .arkt");
    QTemporaryDir output;
    require(output.isValid(), "Could not isolate export files");
    const auto exe = app.arguments().at(1);
    const auto input = app.arguments().at(2);
    const auto sourceBytes = readFile(input);
    require(sourceBytes.startsWith("ARKT"), "Expected the packed Arkita reference fixture");

    const cutlists::WorkModel model(input);
    const auto inspect = [&](const QJsonObject &query) { return model.inspect(query); };
    const auto root = inspect({}).value("items").toArray();
    require(root.size() == 2, "Expected two cabinets at the model root");
    const auto first = root.at(0).toObject().value("id").toString();
    const auto second = root.at(1).toObject().value("id").toString();
    // The painted occurrence appears after the hidden instances in the second entity page.
    const QString ambiguous = "instance_f3e51ff8-a7f9-4cb4-8af9-aea45e28b56c";

    for (const bool french : {true, false}) {
        const auto uiPath = output.filePath(french ? "apercu.csv" : "preview.csv");
        const auto cliPath = output.filePath(french ? "debit.csv" : "cut-list.csv");
        const auto report = cutlists::generate(inspect, french ? QStringList{first} : QStringList{}, french);
        testPreview(report, uiPath, french);
        QStringList args{input, "--lang", french ? "fr" : "en", "--csv", cliPath};
        if (french)
            args.append({"--entity", first});
        const auto diagnostics = runExe(exe, args, 0);
        require(diagnostics.contains(ambiguous.toUtf8()), "The EXE did not report the excluded occurrence");
        const auto bytes = readFile(cliPath);
        require(bytes == readFile(uiPath), "Preview and EXE exports differ");
        require(bytes.startsWith("\xef\xbb\xbf") && bytes.contains("\r\n"), "Excel encoding or line endings missing");
        require(bytes.contains(french ? "\"Côté\";1;900,00;300,00;18,00;\"Chêne; naturel\""
                                      : "\"Côté\",2,900.00,300.00,18.00,\"Chêne; naturel\""),
                "Invalid CSV dimensions, separators or quoting");
        require(bytes.contains((first + "/instance_").toUtf8()) && bytes.contains(second.toUtf8()) == !french &&
                !bytes.contains(ambiguous.toUtf8()), "CSV occurrence linkage or selection is incorrect");
    }
    const auto raw = output.filePath("plain.arkt");
    QFile plain(raw);
    const auto json = qUncompress(sourceBytes.sliced(5));
    require(!json.isEmpty() && plain.open(QIODevice::WriteOnly) && plain.write(json) == json.size(),
            "Could not create the uncompressed fixture");
    plain.close();
    const auto fromRaw = output.filePath("plain.csv");
    runExe(exe, {raw, "--lang", "en", "--csv", fromRaw}, 0);
    require(readFile(fromRaw) == readFile(output.filePath("cut-list.csv")), "Plain and packed models differ");

    QJsonObject request{{"schemaVersion", 1}, {"language", "en"}, {"scope", "drawing"},
                        {"occurrencePaths", QJsonArray{}}, {"document", QJsonDocument::fromJson(json).object()}};
    const auto requestBytes = [&] { return QJsonDocument(request).toJson(QJsonDocument::Compact); };
    const auto fromHost = output.filePath("drawing-from-host.csv");
    runExe(exe, {"--arkita-request-v1", "--csv", fromHost}, 0, requestBytes());
    require(readFile(fromHost) == readFile(fromRaw), "The host snapshot changed the result for the full drawing");

    const auto fullReport = cutlists::generate(inspect, {}, false);
    const auto side = fullReport.rows.front().paths.front();
    const auto nestedPath = side.split(u'/');
    require(nestedPath.size() > 1, "Expected a nested side occurrence");
    request.insert("scope", "selection");
    QJsonArray nestedSelection;
    nestedSelection.append(QJsonArray::fromStringList(nestedPath));
    request.insert("occurrencePaths", nestedSelection);
    const auto selectedFromHost = output.filePath("selection-from-host.csv");
    runExe(exe, {"--arkita-request-v1", "--csv", selectedFromHost}, 0, requestBytes());
    const auto selection = readFile(selectedFromHost);
    require(selection.count("\r\n") == 2 && selection.contains(side.toUtf8()) &&
            selection.contains("\"Côté\",1,900.00,300.00,18.00"), "The host selection did not identify one nested side");
    request.insert("occurrencePaths", QJsonArray{});
    const auto badRequest = output.filePath("invalid-host-request.csv");
    runExe(exe, {"--arkita-request-v1", "--csv", badRequest}, 1, requestBytes());
    require(!QFile::exists(badRequest), "An invalid selection produced a report for the entire drawing");
    request.insert("scope", "drawing");
    request.insert("schemaVersion", 2);
    runExe(exe, {"--arkita-request-v1", "--csv", badRequest}, 1, requestBytes());
    require(!QFile::exists(badRequest), "An unknown request version produced a report");

    const auto broken = output.filePath("truncated.arkt");
    QFile truncated(broken);
    require(truncated.open(QIODevice::WriteOnly) && truncated.write(sourceBytes.first(sourceBytes.size() - 3)) > 0,
            "Could not create truncated fixture");
    truncated.close();
    const auto invalid = output.filePath("invalid.csv");
    runExe(exe, {broken, "--lang", "en", "--csv", invalid}, 1);
    require(!QFile::exists(invalid), "A damaged .arkt produced an export");
    require(readFile(input) == sourceBytes, "The reference model was changed");
}
