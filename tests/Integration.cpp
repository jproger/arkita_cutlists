#include "navigation/SceneViewport.h"
#include "document/DocumentManager.h"
#include "extensions/ExtensionManager.h"

#include <QApplication>
#include <QFileDialog>
#include <QMainWindow>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

using namespace archita::document;

static void require(bool ok, const char *description) {
    if (!ok)
        qFatal("%s", description);
}

struct Fixture {
    QString cabinet, shelf1, shelf2, shelf3, side, ambiguous, loose, secondCabinet;
};

static Fixture openCabinet(DocumentManager &documents, CommandBus &bus, const QString &path) {
    const auto fresh = bus.execute("document.new", {{"startView", "plan-2d"}});
    if (fresh.contains("error"))
        qFatal("Could not create fixture drawing: %s", QJsonDocument(fresh).toJson(QJsonDocument::Compact).constData());
    auto model = *documents.currentWorkDocument();
    model.model.name = "Meuble de référence";
    const auto root = rootCollectionId(model);
    const auto definition = [&](const char *name) {
        DefinitionRecord record;
        record.id = newId(u"definition");
        record.ownedCollectionId = newId(u"collection");
        record.name = QString::fromUtf8(name);
        model.hierarchy.emplace_back(record);
        return record;
    };
    const auto material = [&](const char *name) {
        MaterialRecord record;
        record.identity.id = newId(u"material");
        record.name = QString::fromUtf8(name);
        model.appearance.emplace_back(record);
        return record.identity.id;
    };
    const auto oak = material("Chêne; naturel");
    const auto pine = material("Pin");
    const auto instance = [&](const DefinitionRecord &definition, const QString &owner,
                              Transform4 transform = identityTransform, QString paint = {}, bool hidden = false) {
        InstanceRecord record;
        record.identity = {newId(u"instance"), owner, {}};
        record.definitionId = definition.id;
        record.transform = transform;
        record.hidden = hidden;
        if (!paint.isEmpty())
            record.materialId = paint;
        model.hierarchy.emplace_back(record);
        return record.identity.id;
    };
    const auto box = [&](const DefinitionRecord &def, double width, double depth, double thickness, double level = 0) {
        appendRectangle(model, {0, 0, level}, {width, depth, level}, def.ownedCollectionId);
        const auto id = std::get<FaceRecord>(model.geometry.back()).identity.id;
        require(extrudeWorkFace(model, id, thickness, def.ownedCollectionId, false, false).has_value(), "Could not extrude panel");
    };

    const auto cabinet = definition("Meuble");
    const auto shelf = definition("Tablette");
    box(shelf, .6, .3, .018);
    const auto side = definition("Côté");
    box(side, .9, .3, .018);
    const auto mixed = definition("Pièce bicolore");
    box(mixed, .6, .3, .018);
    for (auto &geometry : model.geometry)
        if (auto *face = std::get_if<FaceRecord>(&geometry); face && face->identity.collectionId == mixed.ownedCollectionId) {
            face->frontMaterialId = pine;
            break;
        }
    const auto joined = definition("Deux panneaux dans un composant");
    box(joined, .6, .3, .018);
    box(joined, .6, .3, .018, .15);
    const auto cabinetId = instance(cabinet, root, identityTransform, oak);
    auto transform = identityTransform;
    transform[14] = .25;
    const auto shelf1 = instance(shelf, cabinet.ownedCollectionId, transform);
    transform[14] = .55;
    const auto shelf2 = instance(shelf, cabinet.ownedCollectionId, transform);
    transform[0] = 1.25;
    transform[14] = .85;
    const auto shelf3 = instance(shelf, cabinet.ownedCollectionId, transform);
    for (int i = 0; i < 65; ++i)
        instance(shelf, cabinet.ownedCollectionId, identityTransform, {}, true);
    const Transform4 upright{0,0,-1,0, 0,1,0,0, 1,0,0,0, 0,0,.9,1};
    const auto sideId = instance(side, cabinet.ownedCollectionId, upright);
    const auto mixedId = instance(mixed, cabinet.ownedCollectionId);
    const auto looseId = instance(joined, cabinet.ownedCollectionId);
    transform = identityTransform;
    transform[12] = 2;
    const auto cabinet2 = instance(cabinet, root, transform, oak);
    const auto packed = work_file::pack(QJsonDocument(documentJson(model)).toJson(QJsonDocument::Compact));
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(packed) == packed.size() && file.commit(), "Could not save fixture");
    const auto opened = bus.execute("document.openWork", {{"path", path}, {"discardChanges", true}});
    if (opened.contains("error"))
        qFatal("Could not open fixture: %s", QJsonDocument(opened).toJson(QJsonDocument::Compact).constData());
    return {cabinetId, shelf1, shelf2, shelf3, sideId, mixedId, looseId, cabinet2};
}

static void testExport(QMainWindow &window, const Fixture &ids, const QString &path, bool french) {
    auto *menu = window.findChild<QMenu *>("extension_arkita.cutlists");
    require(menu && !menu->actions().isEmpty(), "Cutlists action missing from Arkita");
    require(menu->actions().first()->text() == (french ? "Générer la fiche de débit…" : "Generate cut list…"),
            "Unexpected menu language");
    QTimer::singleShot(0, [&] {
        auto *preview = QApplication::activeModalWidget();
        auto *table = preview ? preview->findChild<QTableWidget *>("arkita_cutlists_table") : nullptr;
        require(table && table->rowCount() == 3, "Expected grouped shelves, scaled shelf and side");
        require(table->item(0, 0)->text() == "Côté" && table->item(0, 2)->text() == (french ? "900,00" : "900.00"),
                "Incorrect rotated panel");
        require(table->item(1, 0)->text() == "Tablette" && table->item(1, 1)->text() == (french ? "2" : "4"),
                "Incorrect quantity or hidden occurrence included");
        require(table->item(2, 2)->text() == (french ? "750,00" : "750.00") &&
                table->item(2, 4)->text() == (french ? "18,00" : "18.00"), "Incorrect scaled dimensions");
        const auto *warnings = preview->findChild<QPlainTextEdit *>("arkita_cutlists_warnings");
        require(warnings, "Missing panel warnings");
        const auto warning = warnings->toPlainText();
        require(warning.contains(ids.ambiguous) && warning.contains(french ? "Matériau mixte" : "Mixed, partial"),
                "Mixed material parent and face were not reported");
        require(warning.contains(ids.loose) && warning.contains(french ? "Géométrie directe" : "Direct geometry"),
                "Several ungrouped panels were not reported");
        QTimer::singleShot(0, [&] {
            auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            require(picker && picker->objectName() == "arkita_cutlists_export_dialog", "CSV dialog missing");
            picker->selectFile(path);
            QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
        });
        preview->findChild<QPushButton *>("arkita_cutlists_export")->click();
        qobject_cast<QDialog *>(preview)->accept();
    });
    menu->actions().first()->trigger();
    QFile csvFile(path);
    require(csvFile.open(QIODevice::ReadOnly), "CSV was not saved");
    const auto bytes = csvFile.readAll();
    require(bytes.startsWith("\xef\xbb\xbf") && bytes.contains("\r\n"), "Excel encoding or line endings missing");
    require(bytes.contains(french ? "\"Côté\";1;900,00;300,00;18,00;\"Chêne; naturel\""
                                  : "\"Côté\",2,900.00,300.00,18.00,\"Chêne; naturel\""),
            "Invalid CSV dimensions, separators or quoting");
    require(bytes.contains((ids.cabinet + "/" + ids.shelf1).toUtf8()) &&
            bytes.contains((ids.cabinet + "/" + ids.shelf2).toUtf8()) &&
            bytes.contains((ids.cabinet + "/" + ids.shelf3).toUtf8()) &&
            bytes.contains((ids.cabinet + "/" + ids.side).toUtf8()) && !bytes.contains(ids.ambiguous.toUtf8()) && !bytes.contains(ids.loose.toUtf8()),
            "CSV occurrence linkage is incomplete or ambiguous piece was exported");
    require(bytes.contains(ids.secondCabinet.toUtf8()) == !french, "CSV scope did not follow selection");
}

int main(int argc, char **argv) {
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &message) {
        if (type >= QtWarningMsg) {
            std::fprintf(stderr, "%s\n", message.toUtf8().constData());
            std::fflush(stderr);
        }
    });
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    require(app.arguments().size() == 2, "Expected the extension DLL");
    QTemporaryDir profile;
    require(profile.isValid(), "Could not isolate Arkita profile");
    qputenv("ARCHITA_RECOVERY_DIR", profile.path().toUtf8());
    CommandBus bus;
    DocumentManager documents(bus, false);
    const auto ids = openCabinet(documents, bus, profile.filePath("cabinet.arkt"));
    const auto before = documents.snapshot();
    const auto dll = app.arguments().at(1);
    QStringList selected{ids.cabinet};
    for (const bool french : {true, false}) {
        QSettings settings(profile.filePath("interface.ini"), QSettings::IniFormat);
        settings.setValue("language", french ? "fr" : "en");
        settings.sync();

        QMainWindow window;
        CommandBus extensionBus;
        arkita::ExtensionManager::ModelAccess access;
        access.context = [&] { return QJsonObject{{"entityIds", QJsonArray::fromStringList(selected)}}; };
        access.inspectModel = [&](const QJsonObject &query) { return documents.inspectExtensionModel(query); };
        arkita::ExtensionManager extensions(window, extensionBus, std::move(access));
        if (french) {
            require(extensions.activateLibrary(dll).contains("éditeur approuvé"), "Unsigned DLL passed production trust");
            arkita::ExtensionManager::allowTestFixtures({dll});
        }
        window.findChild<QAction *>("extension_load_action")->trigger();
        auto *picker = window.findChild<QFileDialog *>("extension_file_dialog");
        require(picker, "Arkita extension picker did not open");
        picker->selectFile(dll);
        auto *open = picker->findChild<QPushButton *>("extension_file_accept");
        require(open && open->isEnabled(), "Could not select the extension DLL");
        open->click();
        auto *confirm = window.findChild<QPushButton *>("extension_confirm_action");
        require(confirm, "Arkita extension confirmation did not open");
        confirm->click();
        testExport(window, ids, profile.filePath(french ? "debit.csv" : "cut-list.csv"), french);
        selected.clear();
    }
    require(documents.snapshot() == before, "Cutlists modified the drawing");
}
