// SPDX-License-Identifier: LGPL-3.0-or-later
// Drives the real Main.qml offscreen: welcome view, browsing, every dialog,
// the password prompt and a create -> open round trip. Any QML warning fails
// the test. Set QINDAARCHIVE_SHOT_DIR to save a screenshot of each state.
#include "app_controller.h"
#include "app_setup.h"
#include "archive_document.h"
#include "archive_service.h"
#include "entry_model.h"
#include "job.h"
#include "menu_bridge.h"
#include "test_support.h"
#include <QDir>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QtTest>
#include <file_dialog_adapter.h>

using namespace qa;

namespace {
// Keep tests away from the user's real settings and caches.
struct IsolateSettings {
    IsolateSettings()
    {
        static QTemporaryDir home;
        qputenv("XDG_CONFIG_HOME", home.filePath("config").toUtf8());
        qputenv("XDG_CACHE_HOME", home.filePath("cache").toUtf8());
        QStandardPaths::setTestModeEnabled(true);
    }
} isolateSettings;
} // namespace

class TestAppUi : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_dir;
    QString m_src;
    QStringList m_warnings;
    AppController *m_app = nullptr;
    QindaTK::FileDialogAdapter *m_dialogs = nullptr;
    MenuBridge *m_menu = nullptr;
    QQmlApplicationEngine *m_engine = nullptr;
    QQuickWindow *m_window = nullptr;

    static QQuickItem *findItem(QQuickItem *root, const QString &name)
    {
        if (!root)
            return nullptr;
        if (root->objectName() == name)
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *hit = findItem(child, name))
                return hit;
        return nullptr;
    }
    QObject *find(const QString &name) const
    {
        if (QObject *o = m_window->findChild<QObject *>(name))
            return o;
        return findItem(m_window->contentItem(), name);   // delegates live only in the item tree
    }
    QObject *actions() const { return find("appActions"); }
    void call(const char *method, const QVariant &arg = {})
    {
        if (arg.isValid())
            QVERIFY(QMetaObject::invokeMethod(actions(), method, Q_ARG(QVariant, arg)));
        else
            QVERIFY(QMetaObject::invokeMethod(actions(), method));
    }
    void shot(const QString &name)
    {
        const QString dir = qEnvironmentVariable("QINDAARCHIVE_SHOT_DIR");
        QTest::qWait(150);
        if (!dir.isEmpty())
            m_window->grabWindow().save(dir + "/" + name + ".png");
    }
    bool dialogOpen(const QString &name) const
    {
        QObject *d = find(name);
        return d && d->property("opened").toBool();
    }
    void closeDialog(const QString &name)
    {
        QObject *d = find(name);
        QVERIFY(d);
        QMetaObject::invokeMethod(d, "close");
        QTRY_VERIFY(!d->property("visible").toBool());
    }
    QQuickItem *list() const { return qobject_cast<QQuickItem *>(find("entryList")); }
    ArchiveDocument *current() const { return qobject_cast<ArchiveDocument *>(m_app->current()); }
    QString make(const QString &name, const QString &format, const QString &password = {}, bool hideNames = false)
    {
        CreateRequest req;
        req.archivePath = m_dir.filePath(name);
        req.formatId = format;
        req.options.password = password;
        req.options.encryptHeaders = hideNames;
        for (const QString &e : QDir(m_src).entryList(QDir::AllEntries | QDir::NoDotAndDotDot))
            req.items << SourceItem { m_src + "/" + e, e };
        OperationContext ctx;
        const Result r = ArchiveService().create(req, true, ctx);
        if (!r.ok())
            qWarning() << r.message;
        return r.ok() ? req.archivePath : QString();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_src = m_dir.filePath("src");
        test::makeSampleTree(m_src, { .symlink = false });
        m_app = new AppController(this);
        m_dialogs = new QindaTK::FileDialogAdapter(this);
        m_menu = new MenuBridge(this);
        QVERIFY2(m_menu->lastError().isEmpty(), qPrintable(m_menu->lastError()));
        connectRecentMenu(m_app, m_menu);
        m_engine = new QQmlApplicationEngine(this);
        exposeToQml(*m_engine, m_app, m_dialogs, m_menu, false);
        connect(m_engine, &QQmlEngine::warnings, this, [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                m_warnings << e.toString();
        });
        m_engine->load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!m_engine->rootObjects().isEmpty());
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(m_window);
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
    }

    void welcome()
    {
        QVERIFY(find("welcomeView")->property("visible").toBool());
        shot("01-welcome");
        call("showBackends");
        QTRY_VERIFY(dialogOpen("backendsDialog"));
        shot("02-backends");
        closeDialog("backendsDialog");
    }

    void browse()
    {
        const QString zip = make("ui.zip", "zip");
        m_app->open(zip);
        QTRY_COMPARE_WITH_TIMEOUT(current()->state(), QString("ready"), 20000);
        QVERIFY(find("archiveView")->property("visible").toBool());
        QVERIFY(m_window->title().startsWith("ui.zip"));
        shot("03-archive-root");
        current()->enterFolder("docs/nested");
        current()->entries()->selectRow(0, 0);
        shot("04-subfolder-selected");
        current()->setSearchText("txt");
        QVERIFY(current()->entries()->count() >= 3);
        shot("05-search");
        current()->setSearchText({});
        current()->enterFolder("/");
    }

    void mouseAndKeyboard()
    {
        auto *list = qobject_cast<QQuickItem *>(find("entryList"));
        QVERIFY(list);
        EntryModel *m = current()->entries();
        auto row = [this](const QString &path) { return qobject_cast<QQuickItem *>(find("entryRow_" + path)); };
        QTRY_VERIFY(row("hello.txt"));
        auto centre = [](QQuickItem *item) { return item->mapToScene(QPointF(item->width() / 3, item->height() / 2)).toPoint(); };
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centre(row("hello.txt")));
        QCOMPARE(m->selectedPaths(), QStringList { "hello.txt" });
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::ControlModifier, centre(row("script.sh")));
        QCOMPARE(m->selectionCount(), 2);
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::ControlModifier, centre(row("script.sh")));
        QCOMPARE(m->selectedPaths(), QStringList { "hello.txt" });
        QTest::mouseClick(m_window, Qt::LeftButton, Qt::ShiftModifier, centre(row("docs")));
        QVERIFY(m->selectionCount() >= 3);
        QTest::mouseDClick(m_window, Qt::LeftButton, {}, centre(row("docs")));
        QTRY_COMPARE(current()->currentFolder(), QString("docs"));
        QVERIFY(list->hasActiveFocus());
        QTest::keyClick(m_window, Qt::Key_Backspace);
        QTRY_COMPARE(current()->currentFolder(), QString());
        QTest::keyClick(m_window, Qt::Key_Home);
        QTest::keyClick(m_window, Qt::Key_Down);
        QCOMPARE(m->currentRow(), 1);
        QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(m->selectionCount(), m->count());
        QTest::keyClick(m_window, Qt::Key_W);   // type-ahead to "with space.txt"
        QTest::keyClick(m_window, Qt::Key_I);
        QCOMPARE(m->selectedPaths(), QStringList { "with space.txt" });
        // Header click sorts.
        auto *sizeHeader = qobject_cast<QQuickItem *>(find("headerCell_size"));
        QVERIFY(sizeHeader);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centre(sizeHeader));
        QCOMPARE(m->sortKey(), QString("size"));
        m->sortBy("name");
        if (m->sortKey() != "name" || !m->sortAscending()) m->setSortAscending(true);
    }

    void menusFromCatalog()
    {
        // In-window fallback is visible (no export here) and built from the catalog.
        QVERIFY(m_menu->inWindowMenuVisible());
        QVERIFY(find("appMenuBar")->property("visible").toBool());
        QStringList menuLabels;
        for (const QVariant &m : m_menu->menus())
            menuLabels << m.toMap().value("label").toString();
        QCOMPARE(menuLabels, (QStringList { "File", "Edit", "Archive", "View", "Tools", "Help" }));
        // Activation goes through the coordinator to dispatch().
        current()->entries()->clearSelection();
        QVERIFY(m_menu->activate("edit.select-all"));
        QTRY_COMPARE(current()->entries()->selectionCount(), current()->entries()->count());
        QVERIFY(m_menu->activate("edit.select-none"));
        QTRY_COMPARE(current()->entries()->selectionCount(), 0);
        // State follows the UI: rename needs exactly one selected item.
        QTRY_VERIFY(!m_menu->activate("edit.rename"));
        current()->entries()->selectRow(0, 0);
        QTRY_VERIFY(m_menu->activate("edit.rename"));
        QTRY_VERIFY(dialogOpen("namePrompt"));
        closeDialog("namePrompt");
        // Checkable state mirrors the window.
        const bool details = m_window->property("detailsVisible").toBool();
        QVERIFY(m_menu->activate("view.details"));
        QTRY_COMPARE(m_window->property("detailsVisible").toBool(), !details);
        QVERIFY(m_menu->activate("view.details"));
        // Keyboard shortcuts take the same path.
        current()->entries()->clearSelection();
        list()->forceActiveFocus();
        QTest::keyClick(m_window, Qt::Key_I, Qt::ControlModifier);
        QTRY_COMPARE(current()->entries()->selectionCount(), current()->entries()->count());
        // Recent archives appear in File.
        bool recentFound = false;
        for (const QVariant &m : m_menu->menus())
            for (const QVariant &a : m.toMap().value("actions").toList())
                if (a.toMap().value("id").toString().startsWith("file.recent-"))
                    recentFound = true;
        QVERIFY(recentFound);
    }

    void dialogs()
    {
        current()->entries()->selectRow(2, 0);
        call("extract", true);
        QTRY_VERIFY(dialogOpen("extractDialog"));
        shot("06-extract-dialog");
        closeDialog("extractDialog");

        call("newArchive", QStringList { m_src + "/docs", m_src + "/hello.txt" });
        QTRY_VERIFY(dialogOpen("createDialog"));
        shot("07-create-dialog");
        closeDialog("createDialog");

        call("showProperties");
        QTRY_VERIFY(dialogOpen("propertiesDialog"));
        shot("08-properties");
        closeDialog("propertiesDialog");

        call("rename");
        QTRY_VERIFY(dialogOpen("namePrompt"));
        closeDialog("namePrompt");
        call("deleteSelected");
        QTRY_VERIFY(dialogOpen("deleteConfirm"));
        shot("09-delete-confirm");
        closeDialog("deleteConfirm");
    }

    void passwordPrompt()
    {
        const QString locked = make("hidden.7z", "7z", "open sesame", true);
        if (locked.isEmpty())
            QSKIP("7-Zip cannot create encrypted 7z here");
        m_app->open(locked);
        QTRY_VERIFY_WITH_TIMEOUT(dialogOpen("passwordDialog"), 20000);
        shot("10-password");
        QObject *field = find("passwordField");
        QVERIFY(field);
        field->setProperty("text", "open sesame");
        QMetaObject::invokeMethod(find("passwordDialog"), "accept");
        QTRY_COMPARE_WITH_TIMEOUT(current()->state(), QString("ready"), 20000);
        QVERIFY(current()->encrypted());
        shot("11-unlocked");
    }

    void runningTaskStrip()
    {
        test::makeSampleTree(m_dir.filePath("big"), { .symlink = false, .largeFile = true });
        Job *job = m_app->createArchive({ { "paths", QStringList { m_dir.filePath("big") } }, { "format", "7z" },
                                          { "output", m_dir.filePath("big.7z") }, { "level", 9 } });
        QVERIFY(job);
        shot("12-task-running");
        QTRY_VERIFY_WITH_TIMEOUT(!job->running(), 60000);
        QVERIFY2(job->succeeded(), qPrintable(job->message()));
        QTRY_VERIFY(!find("taskStrip")->property("visible").toBool());
    }

    void noQmlWarnings()
    {
        QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.join('\n')));
    }

    void cleanupTestCase()
    {
        delete m_engine;
        m_engine = nullptr;
    }
};

QTEST_MAIN(TestAppUi)
#include "tst_app_ui.moc"
