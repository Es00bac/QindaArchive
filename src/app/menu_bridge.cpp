// SPDX-License-Identifier: LGPL-3.0-or-later
#include "menu_bridge.h"
#include "menu_catalog.h"
#include <qindaqt/app_shell/menu_export/first_party_composition.h>
#include <QDBusConnection>
#include <QKeySequence>
#include <QPointer>
#include <QWindow>

using QindaQt::AppShell::ActionSpec;

MenuBridge::MenuBridge(QObject *parent)
    : QObject(parent)
{
    m_coordinator.setApplicationName(QStringLiteral("QindaArchive"));
    connect(&m_coordinator, &QindaQt::AppShell::ApplicationCoordinator::menusChanged, this, &MenuBridge::menusChanged);
    connect(&m_coordinator, &QindaQt::AppShell::ApplicationCoordinator::actionRequested, this, &MenuBridge::triggered);
    rebuild();
}

MenuBridge::~MenuBridge()
{
    stopExport();
}

void MenuBridge::rebuild()
{
    const QindaQt::AppShell::Error error = m_coordinator.replaceActions(buildArchiveActions(m_recent));
    if (!error.ok()) {
        m_lastError = error.message;
        qWarning("QindaArchive: menu catalog rejected: %s", qPrintable(error.message));
        return;
    }
    reapply();
}

void MenuBridge::reapply()
{
    for (auto it = m_enabled.cbegin(); it != m_enabled.cend(); ++it)
        static_cast<void>(m_coordinator.setActionEnabled(it.key(), it.value().toBool()));
    for (auto it = m_checked.cbegin(); it != m_checked.cend(); ++it)
        static_cast<void>(m_coordinator.setActionChecked(it.key(), it.value().toBool()));
}

void MenuBridge::setRecent(const QStringList &paths)
{
    const QStringList next = paths.mid(0, kMaxRecentActions);
    if (next == m_recent)
        return;
    m_recent = next;
    rebuild();
}

void MenuBridge::applyState(const QVariantMap &enabled, const QVariantMap &checked)
{
    for (auto it = enabled.cbegin(); it != enabled.cend(); ++it) {
        if (m_enabled.value(it.key()) == it.value() && m_enabled.contains(it.key()))
            continue;
        m_enabled.insert(it.key(), it.value());
        static_cast<void>(m_coordinator.setActionEnabled(it.key(), it.value().toBool()));
    }
    for (auto it = checked.cbegin(); it != checked.cend(); ++it) {
        if (m_checked.value(it.key()) == it.value() && m_checked.contains(it.key()))
            continue;
        m_checked.insert(it.key(), it.value());
        static_cast<void>(m_coordinator.setActionChecked(it.key(), it.value().toBool()));
    }
}

bool MenuBridge::activate(const QString &actionId)
{
    return m_coordinator.activateAction(actionId);
}

QVariantList MenuBridge::shortcuts() const
{
    QVariantList out;
    for (const ActionSpec &a : m_coordinator.actionRegistry().actions())
        out << QVariantMap { { QStringLiteral("id"), a.id },
                             { QStringLiteral("shortcut"), a.shortcut.toString(QKeySequence::PortableText) } };
    return out;
}

void MenuBridge::startExport(QWindow *window)
{
    if (!window || m_export)
        return;
    QPointer<MenuBridge> self(this);
    m_export = QindaQt::AppShell::MenuExport::composeFirstPartyMenuExport(
        m_coordinator, *window, QDBusConnection::sessionBus(), [self](bool localMenuVisible) {
            if (!self || self->m_inWindowMenuVisible == localMenuVisible)
                return;
            self->m_inWindowMenuVisible = localMenuVisible;
            emit self->inWindowMenuVisibleChanged();
        });
    emit inWindowMenuVisibleChanged();
}

void MenuBridge::stopExport()
{
    if (!m_export)
        return;
    m_export.reset();
    m_inWindowMenuVisible = true;
    emit inWindowMenuVisibleChanged();
}
