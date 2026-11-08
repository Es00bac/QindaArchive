// SPDX-License-Identifier: LGPL-3.0-or-later
// The app layer without QML: AppController + ArchiveDocument + EntryModel +
// Job prompts, driven the way the UI drives them.
#include "app_controller.h"
#include "archive_document.h"
#include "archive_service.h"
#include "entry_model.h"
#include "job.h"
#include "test_support.h"
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QUrl>
#include <QtTest>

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

class TestAppDocument : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_dir;
    QString m_src;

    QString make(const QString &name, const QString &format, const QString &password = {})
    {
        CreateRequest req;
        req.archivePath = m_dir.filePath(name);
        req.formatId = format;
        req.options.password = password;
        for (const QString &e : QDir(m_src).entryList(QDir::AllEntries | QDir::NoDotAndDotDot))
            req.items << SourceItem { m_src + "/" + e, e };
        OperationContext ctx;
        return ArchiveService().create(req, true, ctx).ok() ? req.archivePath : QString();
    }

    ArchiveDocument *openDoc(AppController &app, const QString &path)
    {
        app.open(path);
        auto *doc = qobject_cast<ArchiveDocument *>(app.current());
        if (!doc)
            return nullptr;
        QTest::qWaitFor([doc] { return doc->state() != QLatin1String("loading"); }, 20000);
        return doc;
    }

    static bool waitJob(Job *job)
    {
        if (!job)
            return false;
        QTest::qWaitFor([job] { return !job->running(); }, 30000);
        if (!job->succeeded())
            qWarning() << job->title() << job->message() << job->details();
        return job->succeeded();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_src = m_dir.filePath("src");
        test::makeSampleTree(m_src, { .symlink = false });
    }

    void browseSortSelect()
    {
        AppController app;
        const QString zip = make("browse.zip", "zip");
        QVERIFY(!zip.isEmpty());
        ArchiveDocument *doc = openDoc(app, zip);
        QVERIFY(doc);
        QCOMPARE(doc->state(), QString("ready"));
        QVERIFY(doc->canAdd() && doc->canDelete() && doc->canRename());
        EntryModel *m = doc->entries();
        // folders first: "docs", "empty-dir", then files
        QCOMPARE(m->isDirAt(0), true);
        QCOMPARE(m->pathAt(0), QString("docs"));
        doc->activateRow(0);
        QCOMPARE(doc->currentFolder(), QString("docs"));
        QCOMPARE(doc->breadcrumb().size(), 2);
        QCOMPARE(m->pathAt(0), QString("docs/nested"));
        doc->goUp();
        QCOMPARE(doc->currentFolder(), QString());
        QCOMPARE(m->selectedPaths(), QStringList { "docs" });   // came back to where we were
        m->sortBy("size");
        QVERIFY(m->isDirAt(0));
        m->selectAll();
        QCOMPARE(m->selectionCount(), m->count());
        m->invertSelection();
        QCOMPARE(m->selectionCount(), 0);
        m->selectRow(1, 0);
        m->selectRow(3, Qt::ShiftModifier);
        QCOMPARE(m->selectionCount(), 3);
        m->selectRow(2, Qt::ControlModifier);
        QCOMPARE(m->selectionCount(), 2);
        doc->setSearchText("data");
        QVERIFY(m->searching());
        QCOMPARE(m->count(), 1);
        QCOMPARE(m->pathAt(0), QString("docs/nested/deep/data.bin"));
        doc->setSearchText({});
        QVERIFY(doc->summary().contains("files"));
        QVERIFY(!doc->properties().isEmpty());
    }

    void modifyAndReload()
    {
        AppController app;
        const QString zip = make("modify.zip", "zip");
        ArchiveDocument *doc = openDoc(app, zip);
        QVERIFY(doc);
        QVERIFY(waitJob(doc->newFolder("Fresh")));
        QTRY_VERIFY(doc->state() == QLatin1String("ready") && !doc->busy());
        QCOMPARE(doc->entries()->selectedPaths(), QStringList { "Fresh" });
        QVERIFY(waitJob(doc->addPaths({ m_src + "/hello.txt" }, "Fresh")));
        QTRY_VERIFY(!doc->busy());
        QVERIFY(doc->entryInfo("Fresh/hello.txt").contains("size"));
        QVERIFY(waitJob(doc->renameEntry("Fresh", "Renamed")));
        QTRY_VERIFY(!doc->busy());
        QVERIFY(doc->entryInfo("Renamed/hello.txt").contains("size"));
        QVERIFY(waitJob(doc->deletePaths({ "Renamed" })));
        QTRY_VERIFY(!doc->busy());
        QVERIFY(doc->entryInfo("Renamed").isEmpty());
        QCOMPARE(doc->renameEntry("hello.txt", "bad/name"), nullptr);
    }

    void extractWithPasswordPrompt()
    {
        AppController app;
        const QString zip = make("locked.zip", "zip", "s3cret");
        ArchiveDocument *doc = openDoc(app, zip);
        QVERIFY(doc);
        QVERIFY(doc->encrypted());
        int prompts = 0;
        connect(&app, &AppController::promptJobChanged, this, [&] {
            auto *job = qobject_cast<Job *>(app.promptJob());
            if (job && job->prompt() == QLatin1String("password")) {
                ++prompts;
                job->answerPassword(prompts == 1 ? "nope" : "s3cret", true);
            }
        });
        const QString dest = m_dir.filePath("locked-out");
        Job *job = doc->extract(dest, { { "paths", QStringList() }, { "overwrite", "overwrite" } });
        QVERIFY(waitJob(job));
        QCOMPARE(prompts, 2);
        QVERIFY(QFile::exists(dest + "/docs/readme.md"));
        // The document remembers the password: no prompt the second time.
        prompts = 0;
        QVERIFY(waitJob(doc->extract(m_dir.filePath("locked-out-2"), { { "paths", QStringList() } })));
        QCOMPARE(prompts, 0);
    }

    void conflictPromptThroughJob()
    {
        AppController app;
        const QString zip = make("conflict.zip", "zip");
        ArchiveDocument *doc = openDoc(app, zip);
        const QString dest = m_dir.filePath("conflict-out");
        QDir().mkpath(dest);
        QFile f(dest + "/hello.txt");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("keep me\n");
        f.close();
        QString seenPath;
        connect(&app, &AppController::promptJobChanged, this, [&] {
            auto *job = qobject_cast<Job *>(app.promptJob());
            if (job && job->prompt() == QLatin1String("conflict")) {
                seenPath = job->promptData().value("path").toString();
                job->answerConflict("rename");
            }
        });
        QVERIFY(waitJob(doc->extract(dest, { { "paths", QStringList { "hello.txt" } }, { "overwrite", "ask" } })));
        QCOMPARE(seenPath, QString("hello.txt"));
        QVERIFY(QFile::exists(dest + "/hello (2).txt"));
        QFile kept(dest + "/hello.txt");
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("keep me\n"));
    }

    void createAndBatchExtract()
    {
        AppController app;
        const QString out = m_dir.filePath("made.tar.zst");
        Job *job = app.createArchive({ { "paths", QStringList { m_src + "/docs", m_src + "/hello.txt" } },
                                       { "format", "tar.zst" }, { "output", out }, { "level", 3 } });
        QVERIFY(waitJob(job));
        QVERIFY(QFile::exists(out));
        const QVariantMap s = app.suggestCreate({ m_src + "/hello.txt" }, "gz");
        QCOMPARE(s.value("name").toString(), QString("hello.txt.gz"));
        // "Extract here" on a file with two top-level items makes a subfolder.
        QSignalSpy spy(&app, &AppController::jobsChanged);
        app.extractFiles({ out }, {});
        QTRY_VERIFY_WITH_TIMEOUT(app.activeJobs() == 0 && spy.count() > 0, 30000);
        QVERIFY(QFile::exists(m_dir.filePath("made/docs/readme.md")));
        QVERIFY(QFile::exists(m_dir.filePath("made/hello.txt")));
    }

    void dragUrlsAreRealFiles()
    {
        AppController app;
        const QString zip = make("drag.zip", "zip");
        ArchiveDocument *doc = openDoc(app, zip);
        QVERIFY(doc);
        const QStringList urls = doc->dragUrls({ "docs/nested", "hello.txt" });
        QCOMPARE(urls.size(), 2);
        for (const QString &u : urls)
            QVERIFY2(QFileInfo::exists(QUrl(u).toLocalFile()), qPrintable(u));
        QVERIFY(QFileInfo::exists(QUrl(urls.first()).toLocalFile() + "/deep/data.bin")
                || QFileInfo::exists(QUrl(urls.last()).toLocalFile() + "/deep/data.bin"));
    }

    void brokenFileShowsError()
    {
        AppController app;
        QFile f(m_dir.filePath("broken.zip"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("PK\x03\x04 this is not really a zip file at all", 44);
        f.close();
        ArchiveDocument *doc = openDoc(app, f.fileName());
        QVERIFY(doc);
        QCOMPARE(doc->state(), QString("error"));
        QVERIFY(!doc->errorText().isEmpty());
    }
};

QTEST_MAIN(TestAppDocument)
#include "tst_app_document.moc"
