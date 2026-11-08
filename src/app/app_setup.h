// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// QML engine wiring shared by main() and the UI tests.
#include <QQmlApplicationEngine>

class AppController;
namespace QindaTK { class FileDialogAdapter; }

void registerQmlTypes();
void exposeToQml(QQmlApplicationEngine &engine, AppController *app, QindaTK::FileDialogAdapter *dialogs, bool smoke);
