// SPDX-License-Identifier: LGPL-3.0-or-later
// ArchiveService over the real engines: staged extraction, conflict
// policies, zip-slip protection, password retries, smart destinations,
// create/update/convert round trips.
#include "archive_service.h"
#include "engine_registry.h"
#include "path_safety.h"
#include "test_support.h"
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace qa;

namespace {

Interaction noPrompts()
{
    Interaction ui;
    ui.askPassword = [](const QString &, bool) -> std::optional<QString> { return std::nullopt; };
    ui.askConflict = [](const ConflictInfo &) { return ConflictChoice::Skip; };
    return ui;
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

} // namespace

class TestService : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_dir;
    QString m_src;
    QString m_zip;

    QString makeArchive(const QString &name, const QString &format, const QString &password = {})
    {
        CreateRequest req;
        req.archivePath = m_dir.filePath(name);
        req.formatId = format;
        req.options.password = password;
        for (const QString &entry : QDir(m_src).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
            req.items << SourceItem { m_src + QLatin1Char('/') + entry, entry };
        OperationContext ctx;
        const Result r = ArchiveService().create(req, true, ctx);
        if (!r.ok())
            qWarning() << "create failed" << r.message << r.details;
        return r.ok() ? req.archivePath : QString();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_src = m_dir.filePath("src");
        test::makeSampleTree(m_src);
        m_zip = makeArchive("sample.zip", "zip");
        QVERIFY(!m_zip.isEmpty());
    }

    void openAndExtractAll()
    {
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(m_zip, ctx, noPrompts());
        QVERIFY2(opened.result.ok(), qPrintable(opened.result.message));
        QCOMPARE(opened.listing.info.formatId, QString("zip"));
        QVERIFY(test::listingPaths(opened.listing).contains("docs/nested/deep/data.bin"));
        QVERIFY(!opened.readOnly);
        ExtractPlan plan;
        plan.archive = { m_zip, "zip" };
        plan.destination = m_dir.filePath("out-all");
        const ExtractOutcome out = service.extract(plan, opened.listing, ctx, noPrompts());
        QVERIFY2(out.result.ok(), qPrintable(out.result.message));
        test::CompareOptions o;
        o.symlinks = true;
        QCOMPARE(test::compareTrees(m_src, plan.destination, o), QString());
        // no staging folder left behind
        QCOMPARE(QDir(plan.destination).entryList({ ".qindaarchive-*" }, QDir::AllEntries | QDir::Hidden).size(), 0);
    }

    void flattenSelection()
    {
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(m_zip, ctx, noPrompts());
        ExtractPlan plan;
        plan.archive = { m_zip, "zip" };
        plan.destination = m_dir.filePath("out-flat");
        plan.entries = { "docs/nested", "hello.txt" };
        plan.flattenSelection = true;
        const ExtractOutcome out = service.extract(plan, opened.listing, ctx, noPrompts());
        QVERIFY2(out.result.ok(), qPrintable(out.result.message));
        QVERIFY(QFile::exists(plan.destination + "/nested/deep/data.bin"));
        QVERIFY(QFile::exists(plan.destination + "/hello.txt"));
        QVERIFY(!QFile::exists(plan.destination + "/docs"));
        QCOMPARE(out.topLevel.size(), 2);
    }

    void conflictPolicies()
    {
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(m_zip, ctx, noPrompts());
        const QString dest = m_dir.filePath("out-conflict");
        writeFile(dest + "/hello.txt", "mine\n");
        writeFile(dest + "/docs/readme.md", "mine too\n");
        ExtractPlan plan;
        plan.archive = { m_zip, "zip" };
        plan.destination = dest;
        plan.overwrite = OverwritePolicy::Skip;
        ExtractOutcome out = service.extract(plan, opened.listing, ctx, noPrompts());
        QVERIFY(out.result.ok());
        QCOMPARE(readAll(dest + "/hello.txt"), QByteArray("mine\n"));
        QVERIFY(QFile::exists(dest + "/docs/nested/deep/data.bin"));   // merged into the existing folder
        QCOMPARE(out.skipped, 2);

        plan.overwrite = OverwritePolicy::Rename;
        out = service.extract(plan, opened.listing, ctx, noPrompts());
        QVERIFY(out.result.ok());
        QCOMPARE(readAll(dest + "/hello.txt"), QByteArray("mine\n"));
        QCOMPARE(readAll(dest + "/hello (2).txt"), QByteArray("Hello, archive!\n"));

        // Ask: conflicts come in name order (docs/readme.md, then hello.txt).
        // Overwrite the first, then "skip all": hello.txt is not asked about.
        QStringList asked;
        Interaction ui = noPrompts();
        ui.askConflict = [&asked](const ConflictInfo &info) {
            asked << info.relativePath;
            return asked.size() == 1 ? ConflictChoice::Overwrite : ConflictChoice::SkipAll;
        };
        const QString fresh = m_dir.filePath("out-conflict-ask");
        writeFile(fresh + "/hello.txt", "mine\n");
        writeFile(fresh + "/docs/readme.md", "mine too\n");
        writeFile(fresh + "/script.sh", "mine three\n");
        plan.destination = fresh;
        plan.overwrite = OverwritePolicy::Ask;
        out = service.extract(plan, opened.listing, ctx, ui);
        QVERIFY(out.result.ok());
        QCOMPARE(asked.value(0), QString("docs/readme.md"));
        QCOMPARE(asked.value(1), QString("hello.txt"));
        QCOMPARE(asked.size(), 2);   // script.sh skipped silently after "skip all"
        QCOMPARE(readAll(fresh + "/docs/readme.md"), QByteArray("# Readme\n\nQindaArchive test fixture.\n"));
        QCOMPARE(readAll(fresh + "/hello.txt"), QByteArray("mine\n"));
        QCOMPARE(readAll(fresh + "/script.sh"), QByteArray("mine three\n"));
        QVERIFY(QFile::exists(fresh + "/docs/nested/deep/data.bin"));

        // Cancel from the conflict prompt stops with Cancelled.
        ui.askConflict = [](const ConflictInfo &) { return ConflictChoice::Cancel; };
        out = service.extract(plan, opened.listing, ctx, ui);
        QCOMPARE(out.result.status, Status::Cancelled);
    }

    void neverWritesThroughDestinationSymlink()
    {
        // dest/docs is a link to an outside folder: extraction must not write into it.
        const QString outside = m_dir.filePath("outside");
        QDir().mkpath(outside);
        const QString dest = m_dir.filePath("out-link");
        QDir().mkpath(dest);
        QVERIFY(QFile::link(outside, dest + "/docs"));
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(m_zip, ctx, noPrompts());
        ExtractPlan plan;
        plan.archive = { m_zip, "zip" };
        plan.destination = dest;
        plan.overwrite = OverwritePolicy::Rename;
        const ExtractOutcome out = service.extract(plan, opened.listing, ctx, noPrompts());
        QVERIFY(out.result.ok());
        QCOMPARE(QDir(outside).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size(), 0);
        QVERIFY(QFile::exists(dest + "/docs (2)/readme.md"));
    }

    void zipSlipEntriesAreContained()
    {
        // A tar whose member names climb out with "../".
        const QString bsdtar = test::tool("bsdtar");
        if (bsdtar.isEmpty())
            QSKIP("bsdtar missing");
        const QString work = m_dir.filePath("slip/a/b");
        QDir().mkpath(work);
        writeFile(work + "/../../evil.txt", "evil\n");
        writeFile(work + "/fine.txt", "fine\n");
        QProcess p;
        p.setWorkingDirectory(work);
        p.start(bsdtar, { "-cPf", m_dir.filePath("slip.tar"), "../../evil.txt", "fine.txt" });
        QVERIFY(p.waitForFinished());
        QCOMPARE(p.exitCode(), 0);
        const QString dest = m_dir.filePath("slip-out/inner");
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(m_dir.filePath("slip.tar"), ctx, noPrompts());
        QVERIFY(opened.result.ok());
        ExtractPlan plan;
        plan.archive = { m_dir.filePath("slip.tar"), opened.listing.info.formatId };
        plan.destination = dest;
        const ExtractOutcome out = service.extract(plan, opened.listing, ctx, noPrompts());
        Q_UNUSED(out)
        QVERIFY(!QFile::exists(m_dir.filePath("slip-out/evil.txt")));
        QVERIFY(!QFile::exists(m_dir.filePath("evil.txt")));
    }

    void passwordRetries()
    {
        const QString zip = makeArchive("secret.zip", "zip", "hunter2");
        QVERIFY(!zip.isEmpty());
        OperationContext ctx;
        ArchiveService service;
        const OpenResult opened = service.open(zip, ctx, noPrompts());
        QVERIFY(opened.result.ok());
        QVERIFY(opened.listing.info.encryptedEntries);
        QStringList asked;
        Interaction ui = noPrompts();
        ui.askPassword = [&asked](const QString &, bool retry) -> std::optional<QString> {
            asked << (retry ? "retry" : "first");
            return asked.size() == 1 ? QString("wrong") : QString("hunter2");
        };
        ExtractPlan plan;
        plan.archive = { zip, "zip" };
        plan.destination = m_dir.filePath("out-secret");
        const ExtractOutcome out = service.extract(plan, opened.listing, ctx, ui);
        QVERIFY2(out.result.ok(), qPrintable(out.result.message));
        QCOMPARE(out.password, QString("hunter2"));
        QCOMPARE(asked.first(), QString("first"));
        QCOMPARE(asked.last(), QString("retry"));
        QCOMPARE(readAll(plan.destination + "/hello.txt"), QByteArray("Hello, archive!\n"));
        // Giving up cancels cleanly.
        ExtractPlan again = plan;
        again.destination = m_dir.filePath("out-secret-2");
        const ExtractOutcome cancelled = service.extract(again, opened.listing, ctx, noPrompts());
        QCOMPARE(cancelled.result.status, Status::Cancelled);
    }

    void smartDestination()
    {
        ArchiveListing single;
        single.entries << ArchiveEntry { .path = "project", .isDir = true }
                       << ArchiveEntry { .path = "project/a.txt" };
        bool sub = true;
        QCOMPARE(ArchiveService::smartDestination(single, "/x/p.zip", "/x", &sub), QString("/x"));
        QVERIFY(!sub);
        ArchiveListing many;
        many.entries << ArchiveEntry { .path = "a.txt" } << ArchiveEntry { .path = "b.txt" };
        QCOMPARE(ArchiveService::smartDestination(many, "/x/photos.tar.gz", "/x", &sub), QString("/x/photos"));
        QVERIFY(sub);
    }

    void updateThroughService()
    {
        const QString tgz = makeArchive("edit.tar.gz", "tar.gz");
        QVERIFY(!tgz.isEmpty());
        OperationContext ctx;
        ArchiveService service;
        UpdateRequest req;
        req.archive = { tgz, "tar.gz" };
        req.deletes = { "docs/nested" };
        req.renames = { qMakePair(QString("hello.txt"), QString("greeting.txt")) };
        req.newFolders = { "made/here" };
        req.adds = { SourceItem { m_src + "/docs/readme.md", "made/readme-copy.md" } };
        const Result r = service.update(req, ctx, noPrompts());
        QVERIFY2(r.ok(), qPrintable(r.message + "\n" + r.details));
        const OpenResult opened = service.open(tgz, ctx, noPrompts());
        const QSet<QString> paths = test::listingPaths(opened.listing);
        QVERIFY(!paths.contains("docs/nested/notes.txt"));
        QVERIFY(paths.contains("greeting.txt"));
        QVERIFY(!paths.contains("hello.txt"));
        QVERIFY(paths.contains("made/here"));
        QVERIFY(paths.contains("made/readme-copy.md"));
    }

    void createRejectsBadRequests()
    {
        OperationContext ctx;
        ArchiveService service;
        CreateRequest req;
        req.archivePath = m_dir.filePath("two.gz");
        req.formatId = "gz";
        req.items = { { m_src + "/hello.txt", "hello.txt" }, { m_src + "/script.sh", "script.sh" } };
        QVERIFY(!service.create(req, false, ctx).ok());
        req.archivePath = m_zip;
        req.formatId = "zip";
        req.items = { { m_src + "/hello.txt", "hello.txt" } };
        QVERIFY(!service.create(req, false, ctx).ok());   // exists, no replace
        QVERIFY(QFile::exists(m_zip));
    }

    void convertZipToTarXz()
    {
        OperationContext ctx;
        ArchiveService service;
        CreateRequest req;
        req.archivePath = m_dir.filePath("converted.tar.xz");
        req.formatId = "tar.xz";
        const Result r = service.convert({ m_zip, "zip" }, {}, req, false, ctx, noPrompts());
        QVERIFY2(r.ok(), qPrintable(r.message));
        const OpenResult opened = service.open(req.archivePath, ctx, noPrompts());
        QVERIFY(opened.result.ok());
        QCOMPARE(opened.listing.info.formatId, QString("tar.xz"));
        QVERIFY(test::listingPaths(opened.listing).contains("docs/nested/deep/data.bin"));
    }

    void unknownFileIsNotAnArchive()
    {
        writeFile(m_dir.filePath("plain.txt"), "just text, not an archive\n");
        OperationContext ctx;
        const OpenResult opened = ArchiveService().open(m_dir.filePath("plain.txt"), ctx, noPrompts());
        QVERIFY(!opened.result.ok());
    }
};

QTEST_GUILESS_MAIN(TestService)
#include "tst_service.moc"
