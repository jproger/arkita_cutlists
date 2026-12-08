#include "Preview.h"
#include "SheetLayout.h"
#include "WorkModel.h"
#include "Export.h"
#include "JsonInput.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QComboBox>
#include <QLabel>
#include <QTabWidget>
#include <cstdio>
#include <filesystem>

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

static void checkInputRejection(const QString &exe, const QTemporaryDir &folder, const QString &test,
                                const QByteArray &document, const QByteArray &english, const QByteArray &french) {
    const auto exportPath = folder.filePath(test + ".csv");
    const auto verify = [&](const QStringList &arguments, const QByteArray &request = {}) {
        const auto stderrText = runExe(exe, arguments, 1, request);
        if (!stderrText.contains(english) && !stderrText.contains(french))
            qFatal("Expected %s for %s; got %s", english.constData(), qPrintable(test), stderrText.constData());
        require(!QFile::exists(exportPath), "A rejected document left an export behind");
    };
    for (const bool packed : {false, true}) {
        const auto saved = folder.filePath(test + (packed ? "-packed.arkt" : ".arkt"));
        QFile file(saved);
        const auto bytes = packed ? QByteArray("ARKT\x01", 5) + qCompress(document) : document;
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "Could not write a bounded input fixture");
        file.close();
        verify({saved, "--lang", "en", "--csv", exportPath});
    }
    const auto request = QByteArray(R"({"version":1,"action":"cut-list","phase":"open","drawing":)"
        R"({"schemaVersion":1,"language":"en","scope":"drawing","occurrencePaths":[],"document":)") + document + "}}";
    verify({"--arkita-action", "cut-list", "--csv", exportPath}, request);
}

static void testInputLimits(const QString &exe, const QTemporaryDir &folder, const QByteArray &document) {
    require(cutlists::parseBoundedJson(R"({"value":"[{,}]\"hello\\","items":[1,-2e4,true,null]})")
            .value("items").toArray().size() == 4, "The preflight misread valid strings or primitives");

    auto model = QJsonDocument::fromJson(document).object();
    auto geometry = model.value("geometry").toArray();
    const auto hierarchy = model.value("hierarchy").toArray();
    QHash<QString, QString> definitions;
    QHash<QString, int> occurrenceCounts;
    for (const auto &raw : hierarchy) {
        const auto record = raw.toObject();
        if (record.value("kind") == "definition")
            definitions.insert(record.value("ownedCollectionId").toString(), record.value("id").toString());
        if (record.value("kind") == "group" || record.value("kind") == "componentInstance")
            ++occurrenceCounts[record.value("definitionId").toString()];
    }
    auto loopIndex = qsizetype(0);
    for (; loopIndex < geometry.size(); ++loopIndex) {
        const auto record = geometry.at(loopIndex).toObject();
        if (record.value("kind") == "loop" &&
            occurrenceCounts.value(definitions.value(record.value("collectionId").toString())) > 1)
            break;
    }
    require(loopIndex < geometry.size(), "Expected loop geometry in a reused definition");
    const auto originalLoop = geometry.at(loopIndex).toObject();
    auto loop = originalLoop;
    auto edges = loop.value("edges").toArray();
    auto use = edges.first().toObject();
    use.insert("edgeId", QString(cutlists::referenceLengthLimit + 1, u'e'));
    edges.replace(0, use);
    loop.insert("edges", edges);
    geometry.replace(loopIndex, loop);
    model.insert("geometry", geometry);
    checkInputRejection(exe, folder, "oversized-edge-id", QJsonDocument(model).toJson(QJsonDocument::Compact),
                        "geometry reference limits", "références géométriques hors limites");
    loop = originalLoop;
    edges = loop.value("edges").toArray();
    const auto validUse = edges.first();
    while (edges.size() <= cutlists::geometryReferenceLimit) edges.append(validUse);
    loop.insert("edges", edges);
    geometry.replace(loopIndex, loop);
    model.insert("geometry", geometry);
    checkInputRejection(exe, folder, "too-many-loop-edges", QJsonDocument(model).toJson(QJsonDocument::Compact),
                        "geometry reference limits", "références géométriques hors limites");

    const auto dense = QByteArray(R"({"budgetProbe":[)") + QByteArray("0,").repeated(cutlists::jsonTokenLimit) +
                       "0]," + document.sliced(1);
    require(dense.size() < cutlists::inputByteLimit, "The dense fixture must fit the input byte cap");
    checkInputRejection(exe, folder, "too-many-json-tokens", dense, "JSON structure limits", "limites de structure JSON");
    const auto deep = QByteArray(R"({"budgetProbe":)") + QByteArray(cutlists::jsonDepthLimit, '[') +
                      "0" + QByteArray(cutlists::jsonDepthLimit, ']') + "," + document.sliced(1);
    checkInputRejection(exe, folder, "too-deep-json", deep, "JSON structure limits", "limites de structure JSON");
}

static void testRequestDeadline(const QString &exe) {
    QProcess process;
    process.start(exe, {"--arkita-request-v1"});
    require(process.waitForStarted(), "Could not start the request deadline test");
    QElapsedTimer timer;
    timer.start();
    const QByteArray incomplete = R"({"schemaVersion":)";
    require(process.write(incomplete) == incomplete.size(), "Could not write an incomplete test request");
    // Keep the write channel open, as when a host stops sending a request.
    require(process.waitForFinished(cutlists::requestTimeoutMs + 3000), "The incomplete request left the extension blocked");
    const auto diagnostics = QString::fromUtf8(process.readAllStandardError());
    require(timer.elapsed() >= cutlists::requestTimeoutMs - 250 &&
            process.exitStatus() == QProcess::NormalExit && process.exitCode() == 1 &&
            (diagnostics.contains("timed out") || diagnostics.contains("délai")) &&
            process.readAllStandardOutput().isEmpty(), "Request timeout was not reported on stderr");
}

static void testExportLimits(const QTemporaryDir &folder, const QByteArray &drawing) {
    const auto source = folder.filePath("opened.arkt");
    QFile file(source);
    require(file.open(QIODevice::WriteOnly) && file.write(drawing) == drawing.size(), "Could not stage export source");
    file.close();
    const auto simple = [](cutlists::BoundedOutput &out) { return out.write("test") == 4; };
    require(!cutlists::saveExport(source, source, u"pdf", simple), "PDF accepted the source path");
    require(!cutlists::saveExport(folder.filePath("export.txt"), source, u"pdf", simple), "PDF accepted the wrong suffix");
    const auto alias = folder.filePath("drawing-alias.pdf");
    std::error_code error;
    std::filesystem::create_hard_link(source.toStdU16String(), alias.toStdU16String(), error);
    require(!error, "Could not create a hard link for the alias test");
    require(!cutlists::saveExport(alias, source, u"pdf", simple) &&
            !cutlists::saveExport(alias, {}, u"pdf", simple) &&
            readFile(alias) == drawing && readFile(source) == drawing, "PDF export accepted an alias of the source");

    const auto target = folder.filePath("bounded.PDF");
    const QByteArray chunk(64 * 1024, 'x');
    const auto fill = [&](cutlists::BoundedOutput &output) {
        for (auto remaining = cutlists::exportByteLimit; remaining > 0; remaining -= chunk.size())
            if (output.write(chunk) != chunk.size()) return false;
        return true;
    };
    require(cutlists::saveExport(target, {}, u"pdf", fill) && QFile(target).size() == cutlists::exportByteLimit,
            "An export exactly at the byte ceiling failed");
    require(!cutlists::saveExport(target, source, u"pdf", [&](cutlists::BoundedOutput &output) {
        return fill(output) && output.write("!") == 1;
    }) && QFile(target).size() == cutlists::exportByteLimit, "Oversized export replaced an existing file");
    const auto partial = folder.filePath("oversized.csv");
    require(!cutlists::saveExport(partial, {}, u"csv", [&](cutlists::BoundedOutput &output) {
        return fill(output) && output.write("!") == 1;
    }) && !QFile::exists(partial), "An oversized CSV left a partial destination");
}

static void testReportLimits(const cutlists::Inspect &fixture, const QStringList &sidePath) {
    const QJsonObject context{{"documentId", "resource-test"}, {"editPath", QJsonArray{}}};
    QJsonArray roots, geometry;
    QJsonObject definition{{"id", "def_shared"}};
    const QJsonArray transform{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto group = [&](QString id, QString name, QString definitionId) {
        return QJsonObject{{"kind", "group"}, {"id", id}, {"name", name}, {"definitionId", definitionId},
                           {"transform", transform}, {"materialId", "test_material"}};
    };
    const cutlists::Inspect inspect = [&](const QJsonObject &query) -> QJsonObject {
        QJsonArray records, items;
        const auto section = query.value("section").toString();
        if (section == "entities") records = query.contains("definitionId") ? geometry : roots;
        if (section == "definitions") records = QJsonArray{definition};
        if (section == "materials") records = QJsonArray{QJsonObject{{"id", "test_material"}, {"name", "Oak"}}};
        auto i = qsizetype(query.value("offset").toInt());
        const auto end = std::min(i + query.value("limit").toInt(), records.size());
        for (; i < end; ++i) items.append(records.at(i));
        QJsonObject result{{"context", context}, {"items", items}};
        if (end < records.size()) result.insert("nextOffset", end);
        return result;
    };
    const auto expectError = [&](const QByteArray &code, const QList<QStringList> &selection = {}) {
        try {
            cutlists::generateForPaths(inspect, selection, false);
        } catch (const std::runtime_error &error) {
            require(QByteArray(error.what()) == code, error.what());
            return;
        }
        qFatal("Expected rejection: %s", code.constData());
    };

    for (int i = 0; i < 2048; ++i) geometry.append(QJsonObject{{"kind", "guidePoint"}});
    for (int i = 0; i < 130; ++i) roots.append(group("part_" + QString::number(i), "Part", "def_shared"));
    expectError("model_too_large");
    roots = QJsonArray{group("segment/child", "Part", "def_shared")};
    expectError("invalid_document", {QStringList{"segment", "child"}});

    roots = {};
    for (int i = 0; i < cutlists::warningLimit + 10; ++i)
        roots.append(group("part_" + QString::number(i), QString(cutlists::reportLabelLimit, u'A'), "missing"));
    const auto warningReport = cutlists::generateForPaths(inspect, {}, false);
    require(warningReport.warnings.size() == cutlists::warningLimit &&
            warningReport.warnings.last() == "11 additional warnings omitted.", "Warning count or summary is incorrect");
    for (const auto &warning : warningReport.warnings)
        require(warning.size() <= cutlists::warningTextLimit, "Warning text exceeded its ceiling");

    // Reuse the cabinet's real panel geometry; give its occurrences distinct report labels.
    QString definitionId;
    for (const auto &segment : sidePath) {
        QJsonObject query{{"section", "entities"}, {"limit", 64}};
        if (!definitionId.isEmpty()) query.insert("definitionId", definitionId);
        QString next;
        for (;;) {
            const auto response = fixture(query);
            for (const auto &record : response.value("items").toArray())
                if (record.toObject().value("id").toString() == segment)
                    next = record.toObject().value("definitionId").toString();
            if (!next.isEmpty() || !response.contains("nextOffset")) break;
            query.insert("offset", response.value("nextOffset"));
        }
        require(!next.isEmpty(), "Could not find the reference panel");
        definitionId = next;
    }
    geometry = fixture({{"section", "entities"}, {"definitionId", definitionId}, {"limit", 128}}).value("items").toArray();
    for (qsizetype i = 0; i < geometry.size(); ++i) {
        auto record = geometry.at(i).toObject();
        record.remove("frontMaterialId");
        record.remove("backMaterialId");
        geometry.replace(i, record);
    }
    roots = QJsonArray{group("part_0", "Part", "def_shared")};
    require(cutlists::generateForPaths(inspect, {}, false).rows.size() == 1, "Resource fixture must produce a valid panel");
    for (int i = 1; i < 2000; ++i)
        roots.append(group("part_" + QString::number(i), QString(500, u'A') + QString::number(i), "def_shared"));
    expectError("report_too_large");
}

static void testSheetLayout() {
    const cutlists::Report report{{
        {"Panels", "Oak", {58'000, 30'000, 1800}, {"a", "b"}, "oak"},
        {"Other material", "Oak", {58'000, 30'000, 1800}, {"c"}, "other-oak"},
        {"Other thickness", "Oak", {58'000, 30'000, 2200}, {"d"}, "oak"},
        {"Too wide", "Oak", {80'000, 60'000, 1800}, {"e"}, "oak"},
        {"Unspecified", {}, {10'000, 10'000, 1800}, {"f"}, {}},
    }, {}};
    const auto plan = cutlists::planSheets(report, {60'000, 63'000, 300, 1000, false});
    require(plan.sheets.size() == 3 && plan.unplaced.size() == 2, "Stock mixed materials or thicknesses or accepted an invalid panel");
    const auto &pieces = plan.sheets.front().pieces;
    require(pieces.size() == 2 && pieces[0].x == 1000 && pieces[0].y == 1000 &&
            pieces[1].y == pieces[0].y + pieces[0].width + 300 && pieces[1].occurrence == 1,
            "The trim, part count or saw kerf was lost");
    const cutlists::Report single{{report.rows.front()}, {}};
    const auto locked = cutlists::planSheets(single, {32'000, 60'000, 300, 1000, false});
    const auto rotated = cutlists::planSheets(single, {32'000, 60'000, 300, 1000, true});
    require(locked.sheets.empty() && locked.unplaced.front().second == 2 &&
            rotated.sheets.size() == 2 && rotated.unplaced.empty() &&
            rotated.sheets.front().pieces.front().rotated, "Grain rotation must require opt-in");
}

static void testPreview(const cutlists::Report &report, const QString &path, const QString &pdf, bool french) {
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
        auto *tabs = preview->findChild<QTabWidget *>("cutlists_tabs");
        require(tabs && tabs->count() == 2, "Cutting plan tab missing");
        tabs->setCurrentIndex(1);
        auto *exportPdf = preview->findChild<QPushButton *>("export_cutting_plan");
        require(exportPdf && !exportPdf->isEnabled(), "The export was enabled before calculating");
        preview->findChild<QPushButton *>("calculate_cutting_plan")->click();
        auto *sheets = preview->findChild<QComboBox *>("sheet_selector");
        const auto parts = preview->findChild<QTableWidget *>("sheet_parts")->rowCount();
        if (!exportPdf->isEnabled() || sheets->count() < 1 || parts < 1)
            qFatal("Preview PDF=%d sheets=%d index=%d details=%d (%s)", exportPdf->isEnabled(), sheets->count(),
                sheets->currentIndex(), parts, qPrintable(preview->findChild<QLabel *>("cutting_plan_status")->text()));
        QTimer::singleShot(0, [&] {
            auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            require(picker && picker->acceptMode() == QFileDialog::AcceptSave, "PDF picker missing");
            picker->selectFile(pdf);
            QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
        });
        exportPdf->click();
        const auto bytes = readFile(pdf);
        const auto trailer = bytes.lastIndexOf("startxref");
        bool numberOk = false;
        const auto offset = trailer < 0 ? -1 : bytes.sliced(trailer + 9).simplified().split(' ').front().toLongLong(&numberOk);
        require(bytes.startsWith("%PDF-") && numberOk && offset > 0 && offset < trailer &&
                bytes.sliced(offset).startsWith("xref") && bytes.trimmed().endsWith("%%EOF"), "Exported PDF has an invalid cross-reference table");
        preview->accept();
    });
    cutlists::showReport(report, french);
}

static void testPdfPageLimit(const QString &pdf) {
    cutlists::Row panel{"Panel", "Oak", {200'000, 100'000, 1800}, {}, "oak"};
    for (int i = 0; i <= cutlists::pdfPageLimit; ++i)
        panel.paths.append("part_" + QString::number(i));
    const cutlists::Report report{{std::move(panel)}, {}};
    QTimer::singleShot(0, [&] {
        auto *preview = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        require(preview != nullptr, "Missing preview for PDF page limit");
        preview->findChild<QTabWidget *>("cutlists_tabs")->setCurrentIndex(1);
        preview->findChild<QPushButton *>("calculate_cutting_plan")->click();
        require(preview->findChild<QComboBox *>("sheet_selector")->count() == cutlists::pdfPageLimit + 1,
                "The PDF page limit fixture did not generate enough sheets");
        QTimer::singleShot(0, [&] {
            auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            require(picker != nullptr, "Missing PDF picker for the page limit");
            picker->selectFile(pdf);
            QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
        });
        preview->findChild<QPushButton *>("export_cutting_plan")->click();
        require(!QFile::exists(pdf) &&
                preview->findChild<QLabel *>("cutting_plan_status")->text().contains("export limits"),
                "An export beyond the PDF page limit did not fail cleanly");
        preview->accept();
    });
    cutlists::showReport(report, false);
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
    testSheetLayout();
    QTemporaryDir output;
    require(output.isValid(), "Could not isolate export files");
    const auto exe = app.arguments().at(1);
    const auto input = app.arguments().at(2);
    const auto sourceBytes = readFile(input);
    require(sourceBytes.startsWith("ARKT"), "Expected the packed Arkita reference fixture");
    testExportLimits(output, sourceBytes);
    testRequestDeadline(exe);
    testPdfPageLimit(output.filePath("too-many-sheets.pdf"));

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
        testPreview(report, uiPath, output.filePath(french ? "debit.pdf" : "cutting-plan.pdf"), french);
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
    testInputLimits(exe, output, json);
    const auto fromRaw = output.filePath("plain.csv");
    runExe(exe, {raw, "--lang", "en", "--csv", fromRaw}, 0);
    require(readFile(fromRaw) == readFile(output.filePath("cut-list.csv")), "Plain and packed models differ");

    QJsonObject request{{"schemaVersion", 1}, {"language", "en"}, {"scope", "drawing"},
                        {"occurrencePaths", QJsonArray{}}, {"document", QJsonDocument::fromJson(json).object()}};
    const auto requestBytes = [&] { return QJsonDocument(request).toJson(QJsonDocument::Compact); };
    const auto fromHost = output.filePath("drawing-from-host.csv");
    runExe(exe, {"--arkita-request-v1", "--csv", fromHost}, 0, requestBytes());
    require(readFile(fromHost) == readFile(fromRaw), "The host snapshot changed the result for the full drawing");

    const QJsonObject catalogueRequest{{"version", 1}, {"action", "cut-list"}, {"phase", "open"},
        {"locale", "en"}, {"drawing", request}};
    const auto catalogueBytes = QJsonDocument(catalogueRequest).toJson(QJsonDocument::Compact);
    const auto catalogueCsv = output.filePath("catalogue.csv");
    runExe(exe, {"--arkita-action", "cut-list", "--csv", catalogueCsv}, 0, catalogueBytes);
    require(readFile(catalogueCsv) == readFile(fromHost), "The catalogue changed the active drawing result");
    QProcess window;
    window.start(exe, {"--arkita-action", "cut-list"});
    require(window.waitForStarted() && window.write(catalogueBytes) == catalogueBytes.size(),
            "Could not launch the catalogue interface");
    window.closeWriteChannel();
    require(window.waitForReadyRead(5000) && window.readAllStandardOutput().trimmed() == R"({"ready":true})" &&
            window.state() != QProcess::NotRunning, "The catalogue window did not acknowledge the request");
    window.kill();
    require(window.waitForFinished(5000), "Catalogue test window did not stop");

    const auto fullReport = cutlists::generate(inspect, {}, false);
    const auto side = fullReport.rows.front().paths.front();
    const auto nestedPath = side.split(u'/');
    require(nestedPath.size() > 1, "Expected a nested side occurrence");
    testReportLimits(inspect, nestedPath);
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
