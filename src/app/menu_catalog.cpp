// SPDX-License-Identifier: LGPL-3.0-or-later
#include "menu_catalog.h"
#include <QFileInfo>
#include <QKeySequence>

using QindaQt::AppShell::ActionSpec;

namespace {

struct Menu { const char *id; const char *label; int order; };
constexpr Menu kFile { "file", "File", 0 };
constexpr Menu kEdit { "edit", "Edit", 10 };
constexpr Menu kArchive { "archive", "Archive", 20 };
constexpr Menu kView { "view", "View", 30 };
constexpr Menu kTools { "tools", "Tools", 40 };
constexpr Menu kHelp { "help", "Help", 50 };

ActionSpec action(const Menu &menu, const char *id, const char *label, const char *shortcut, int order,
                  bool checkable = false, bool destructive = false)
{
    ActionSpec spec;
    // Labels hold UTF-8 ("…"); fromUtf8, never fromLatin1.
    spec.id = QString::fromUtf8(id);
    spec.menuId = QString::fromUtf8(menu.id);
    spec.menuLabel = QString::fromUtf8(menu.label);
    spec.menuOrder = menu.order;
    spec.label = QString::fromUtf8(label);
    spec.shortcut = QKeySequence(QString::fromUtf8(shortcut));
    spec.order = order;
    spec.checkable = checkable;
    spec.destructive = destructive;
    return spec;
}

} // namespace

QList<ActionSpec> buildArchiveActions(const QStringList &recentPaths)
{
    QList<ActionSpec> a {
        action(kFile, "file.new", "New Archive…", "Ctrl+N", 0),
        action(kFile, "file.open", "Open…", "Ctrl+O", 1),
        action(kFile, "file.close", "Close Tab", "Ctrl+W", 20),
        action(kFile, "file.convert", "Convert To…", "Ctrl+Shift+C", 21),
        action(kFile, "file.properties", "Properties", "Alt+Return", 22),
        action(kFile, "file.quit", "Quit", "Ctrl+Q", 30),

        action(kEdit, "edit.select-all", "Select All", "Ctrl+A", 0),
        action(kEdit, "edit.invert", "Invert Selection", "Ctrl+I", 1),
        action(kEdit, "edit.select-none", "Select None", "Ctrl+D", 2),
        action(kEdit, "edit.rename", "Rename…", "F2", 10),
        action(kEdit, "edit.delete", "Delete", "Del", 11, false, true),
        action(kEdit, "edit.new-folder", "New Folder…", "Ctrl+Shift+N", 12),
        action(kEdit, "edit.find", "Find in Archive", "Ctrl+F", 20),

        action(kArchive, "archive.extract", "Extract…", "Ctrl+E", 0),
        action(kArchive, "archive.extract-here", "Extract Here", "Ctrl+Shift+E", 1),
        action(kArchive, "archive.add-files", "Add Files…", "Ctrl+Shift+A", 10),
        action(kArchive, "archive.add-folder", "Add Folder…", "Ctrl+Shift+F", 11),
        action(kArchive, "archive.test", "Test Integrity", "Ctrl+T", 20),
        action(kArchive, "archive.reload", "Reload", "F5", 21),

        action(kView, "view.up", "Up One Folder", "Alt+Up", 0),
        action(kView, "view.next-tab", "Next Tab", "Ctrl+Tab", 1),
        action(kView, "view.prev-tab", "Previous Tab", "Ctrl+Shift+Tab", 2),
        action(kView, "view.details", "Details Panel", "Ctrl+B", 10, true),
        action(kView, "view.toolbar", "Toolbar", "Ctrl+Shift+T", 11, true),
        action(kView, "view.statusbar", "Status Bar", "Ctrl+Shift+S", 12, true),

        action(kTools, "tools.backends", "Formats and Backends…", "Ctrl+Shift+K", 0),
        action(kTools, "tools.open-after", "Open Folder After Extracting", "Ctrl+Shift+O", 10, true),

        action(kHelp, "help.formats", "Supported Formats", "F1", 0),
        action(kHelp, "help.about", "About QindaArchive", "Shift+F1", 1),
    };
    for (int i = 0; i < recentPaths.size() && i < kMaxRecentActions; ++i) {
        QString name = QFileInfo(recentPaths.at(i)).fileName().trimmed();
        if (name.size() > 100)
            name = name.left(99) + QStringLiteral("…");
        ActionSpec spec = action(kFile, "file.recent", "Recent", "Ctrl+Alt+1", 2 + i);
        spec.id = QStringLiteral("file.recent-%1").arg(i + 1);
        spec.label = QStringLiteral("Recent: %1").arg(name.isEmpty() ? QStringLiteral("archive") : name);
        spec.shortcut = QKeySequence(QStringLiteral("Ctrl+Alt+%1").arg(i + 1));
        spec.accessibleDescription = recentPaths.at(i).left(QindaQt::AppShell::MaximumDiagnosticLength);
        a << spec;
    }
    return a;
}
