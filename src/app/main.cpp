// SPDX-License-Identifier: LGPL-3.0-or-later
#include "app_controller.h"
#include "app_setup.h"
#include "archive_document.h"
#include "cli.h"
#include "entry_model.h"
#include "job.h"
#include "menu_bridge.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <file_dialog_adapter.h>
#include <native_file_dialog_backend.h>

namespace {

void addOptions(QCommandLineParser &cli)
{
    cli.setApplicationDescription(QStringLiteral("QindaArchive — open, extract and create archives of every kind."));
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Archives to open, or files for a batch action."), QStringLiteral("[files...]"));
    cli.addOption({ QStringLiteral("extract-here"), QStringLiteral("Extract each archive next to itself (smart subfolder) and exit.") });
    cli.addOption({ QStringLiteral("extract-to"), QStringLiteral("Extract each archive into <dir> (smart subfolder) and exit."), QStringLiteral("dir") });
    cli.addOption({ QStringLiteral("extract"), QStringLiteral("Ask where to extract the archives, then exit.") });
    cli.addOption({ QStringLiteral("compress"), QStringLiteral("Show the New Archive dialog for the files, then exit.") });
    cli.addOption({ QStringLiteral("compress-as"), QStringLiteral("Compress the files into a new <format> archive next to them (zip, 7z, tar.gz, ...) and exit."), QStringLiteral("format") });
    cli.addOption({ QStringLiteral("add-to"), QStringLiteral("Add the files to <archive> and exit."), QStringLiteral("archive") });
    cli.addOption({ QStringLiteral("list"), QStringLiteral("Print the contents of the archive (no window).") });
    cli.addOption({ QStringLiteral("test"), QStringLiteral("Test the archives' integrity (no window).") });
    cli.addOption({ QStringLiteral("formats"), QStringLiteral("Print every known format and what can read/write it (no window).") });
    cli.addOption({ QStringLiteral("backends"), QStringLiteral("Print the archive backends and their status (no window).") });
    cli.addOption({ QStringLiteral("password"), QStringLiteral("Password for --list/--test."), QStringLiteral("password") });
    cli.addOption({ QStringLiteral("smoke-test"), QStringLiteral("Load the interface and exit (CI).") });
    cli.addOption({ QStringLiteral("screenshot"), QStringLiteral("Save a window screenshot to <path> and exit."), QStringLiteral("path") });
}

bool headlessRequested(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        const QByteArray a(argv[i]);
        if (a == "--list" || a == "--test" || a == "--formats" || a == "--backends" || a == "--help" || a == "-h"
            || a == "--version" || a == "-v")
            return true;
    }
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    if (headlessRequested(argc, argv)) {
        QCoreApplication app(argc, argv);
        app.setOrganizationName(QStringLiteral("Qinda"));
        app.setApplicationName(QStringLiteral("QindaArchive"));
        app.setApplicationVersion(QStringLiteral(QINDAARCHIVE_VERSION));
        QCommandLineParser cli;
        addOptions(cli);
        cli.process(app);
        return runHeadless(cli);
    }

    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("Qinda"));
    app.setApplicationName(QStringLiteral("QindaArchive"));
    app.setApplicationDisplayName(QStringLiteral("QindaArchive"));
    app.setApplicationVersion(QStringLiteral(QINDAARCHIVE_VERSION));
    app.setDesktopFileName(QStringLiteral("org.qinda.QindaArchive"));
    QCommandLineParser cli;
    addOptions(cli);
    cli.process(app);

    AppController controller;
    QindaTK::FileDialogAdapter dialogs;
    dialogs.setBackend(std::make_shared<QindaTK::NativeFileDialogBackend>());
    const QStringList files = cli.positionalArguments();
    if (cli.isSet(QStringLiteral("extract-here")))
        controller.setBatch(QStringLiteral("extract-here"), files, {});
    else if (cli.isSet(QStringLiteral("extract-to")))
        controller.setBatch(QStringLiteral("extract-to"), files, cli.value(QStringLiteral("extract-to")));
    else if (cli.isSet(QStringLiteral("extract")))
        controller.setBatch(QStringLiteral("extract"), files, {});
    else if (cli.isSet(QStringLiteral("compress")))
        controller.setBatch(QStringLiteral("compress"), files, {});
    else if (cli.isSet(QStringLiteral("compress-as")))
        controller.setBatch(QStringLiteral("compress-as"), files, cli.value(QStringLiteral("compress-as")));
    else if (cli.isSet(QStringLiteral("add-to")))
        controller.setBatch(QStringLiteral("add-to"), files, cli.value(QStringLiteral("add-to")));

    MenuBridge menu;
    connectRecentMenu(&controller, &menu);
    QQmlApplicationEngine engine;
    exposeToQml(engine, &controller, &dialogs, &menu, cli.isSet(QStringLiteral("smoke-test")));
    bool warnings = false;
    QObject::connect(&engine, &QQmlEngine::warnings, &app, [&warnings](const QList<QQmlError> &list) {
        for (const QQmlError &e : list)
            qWarning().noquote() << e.toString();
        warnings = true;
    });
    QObject::connect(&controller, &AppController::batchFinished, &app, [&app](int code) {
        QTimer::singleShot(900, &app, [&app, code] { app.exit(code); });
    });
    const bool batch = !controller.batchMode().isEmpty();
    engine.load(QUrl(batch ? QStringLiteral("qrc:/qml/BatchWindow.qml") : QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (batch) {
        QTimer::singleShot(0, &controller, &AppController::startBatch);
    } else {
        // Hand the menus to the desktop's global menu; the in-window menu bar
        // stays visible until the export is live (fail-closed).
        menu.startExport(qobject_cast<QQuickWindow *>(engine.rootObjects().first()));
        for (const QString &f : files)
            controller.open(f);
    }

    if (cli.isSet(QStringLiteral("smoke-test")) || cli.isSet(QStringLiteral("screenshot"))) {
        QTimer::singleShot(files.isEmpty() ? 1200 : 2500, &app, [&] {
            if (cli.isSet(QStringLiteral("screenshot"))) {
                auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
                if (!window || !window->grabWindow().save(cli.value(QStringLiteral("screenshot")))) {
                    app.exit(2);
                    return;
                }
            }
            app.exit(warnings ? 3 : 0);
        });
    }
    const int result = app.exec();
    menu.stopExport();   // before the window it announced goes away
    return result;
}
