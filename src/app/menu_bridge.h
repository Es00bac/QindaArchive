// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// The application's menus as QindaQt AppShell actions ("Menu" in QML).
// One catalog (menu_catalog.cpp) feeds the desktop's global menu (exported
// over D-Bus by composeFirstPartyMenuExport), the in-window fallback
// AppMenuBar and every keyboard shortcut; all three activate the same ids.
// AGENT-CONTRACT: QML owns state — it pushes enabled/checked maps through
// applyState() and dispatches `triggered(id)` (Main.qml dispatch()). The
// registry rejects actions without a shortcut, so every id has one.
// AGENT-GUARD: stopExport() must run before the window is destroyed; the
// export announces that window to the desktop.
#include <qindaqt/app_shell/application_coordinator.h>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <memory>

class QWindow;

class MenuBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList menus READ menus NOTIFY menusChanged)
    Q_PROPERTY(bool inWindowMenuVisible READ inWindowMenuVisible NOTIFY inWindowMenuVisibleChanged)
    Q_PROPERTY(bool exportStarted READ exportStarted NOTIFY inWindowMenuVisibleChanged)
public:
    explicit MenuBridge(QObject *parent = nullptr);
    ~MenuBridge() override;

    QVariantList menus() const { return m_coordinator.menus(); }
    bool inWindowMenuVisible() const { return m_inWindowMenuVisible; }
    bool exportStarted() const { return m_export != nullptr; }
    QindaQt::AppShell::ApplicationCoordinator &coordinator() { return m_coordinator; }
    QString lastError() const { return m_lastError; }

    // Recent archives appear as File ▸ "Recent: name" entries (at most 6).
    void setRecent(const QStringList &paths);
    Q_INVOKABLE QString recentPath(int index) const { return m_recent.value(index); }
    // Every id present is applied; ids not in the maps keep their state.
    Q_INVOKABLE void applyState(const QVariantMap &enabled, const QVariantMap &checked);
    Q_INVOKABLE bool activate(const QString &actionId);
    // Flattened [{id, shortcut}] for QML Shortcut items.
    Q_INVOKABLE QVariantList shortcuts() const;

    void startExport(QWindow *window);
    void stopExport();

signals:
    void menusChanged();
    void inWindowMenuVisibleChanged();
    void triggered(const QString &actionId);

private:
    void rebuild();
    void reapply();
    QindaQt::AppShell::ApplicationCoordinator m_coordinator;
    std::unique_ptr<QObject> m_export;
    QStringList m_recent;
    QVariantMap m_enabled;
    QVariantMap m_checked;
    bool m_inWindowMenuVisible = true;
    QString m_lastError;
};
