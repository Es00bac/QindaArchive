// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// QML engine wiring shared by main() and the UI tests.
#include <QQmlApplicationEngine>

class AppController;
class MenuBridge;
namespace QindaTK { class FileDialogAdapter; }

void registerQmlTypes();
void exposeToQml(QQmlApplicationEngine &engine, AppController *app, QindaTK::FileDialogAdapter *dialogs,
                 MenuBridge *menu, bool smoke);
// Keeps the menu catalog's recent entries in step with the controller.
void connectRecentMenu(AppController *app, MenuBridge *menu);
