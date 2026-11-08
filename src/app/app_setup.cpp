// SPDX-License-Identifier: LGPL-3.0-or-later
#include "app_setup.h"
#include "app_controller.h"
#include "archive_document.h"
#include "entry_model.h"
#include "job.h"
#include <QQmlContext>
#include <file_dialog_adapter.h>

void registerQmlTypes()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    qmlRegisterUncreatableType<Job>("QindaArchive", 1, 0, "Job", QStringLiteral("Created by the application"));
    qmlRegisterUncreatableType<ArchiveDocument>("QindaArchive", 1, 0, "ArchiveDocument", QStringLiteral("Created by the application"));
    qmlRegisterUncreatableType<EntryModel>("QindaArchive", 1, 0, "EntryModel", QStringLiteral("Created by the application"));
}

void exposeToQml(QQmlApplicationEngine &engine, AppController *app, QindaTK::FileDialogAdapter *dialogs, bool smoke)
{
    registerQmlTypes();
    engine.rootContext()->setContextProperty(QStringLiteral("App"), app);
    engine.rootContext()->setContextProperty(QStringLiteral("Dialogs"), dialogs);
    engine.rootContext()->setContextProperty(QStringLiteral("smokeMode"), smoke);
}

