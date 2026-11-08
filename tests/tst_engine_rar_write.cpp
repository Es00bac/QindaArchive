// SPDX-License-Identifier: LGPL-3.0-or-later
// Tests of the RAR engine that need the proprietary `rar` creator (create, update, volumes,
// encryption, comments, recovery records). Point QINDAARCHIVE_TOOL_RAR at a rar binary, or put
// rar on PATH; otherwise every test skips.
#include "engines/engine_factories.h"
#include "test_support.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace qa;

class TestEngineRarWrite : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine;
    QTemporaryDir m_dir;
    QString m_rar;
    bool haveUnrar() const { return !test::tool(QStringLiteral("unrar")).isEmpty(); }

private slots:
    void initTestCase()
    {
        m_engine = createRarEngine();
        QFile f(m_dir.filePath(QStringLiteral("sample.rar")));
        if (f.open(QIODevice::WriteOnly)) f.write("Rar!");
        m_rar = f.fileName();
    }

    void createRoundTrip_data()
    {
        QTest::addColumn<int>("level");
        QTest::addColumn<QString>("method");
        QTest::addColumn<bool>("solid");
        QTest::addColumn<QString>("prefix");
        QTest::newRow("default") << -1 << "" << true << "tree";
        QTest::newRow("stored") << 0 << "rar5" << false << "tree";
        QTest::newRow("max solid") << 9 << "rar5" << true << "tree";
        QTest::newRow("rar4") << 3 << "rar4" << true << "tree";
        QTest::newRow("prefix") << 3 << "rar5" << false << "pre/fix/tree";
    }
    void createRoundTrip()
    {
        if (!needRar()) return;
        QFETCH(int, level); QFETCH(QString, method); QFETCH(bool, solid); QFETCH(QString, prefix);
        QTemporaryDir src;
        const QString tree = src.filePath(QStringLiteral("tree"));
        test::makeSampleTree(tree, {});
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(QStringLiteral("made-%1.rar").arg(QTest::currentDataTag()).replace(' ', '_'));
        req.items = { { tree, prefix } };
        req.options.level = level;
        req.options.method = method;
        req.options.solid = solid;
        OperationContext ctx;
        const Result r = m_engine->create(req, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY2(QDir(m_dir.path()).entryList({ QStringLiteral(".qa-*") }, QDir::Files | QDir::Hidden).isEmpty(), "temp file left");
        ArchiveListing l;
        QVERIFY(m_engine->list({ req.archivePath, QStringLiteral("rar") }, QString(), ctx, l).ok());
        QCOMPARE(l.info.solid, solid);
        if (level == 0)
            for (const ArchiveEntry &e : l.entries) if (!e.isDir) QVERIFY2(e.method.contains(QStringLiteral("-m0")), qPrintable(e.method));
        if (method == QLatin1String("rar4"))   // rar 7.x cannot write RAR 4 and must say so
            QVERIFY(l.info.formatName.contains(QStringLiteral("RAR 4")) || !r.warnings.isEmpty());
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = { req.archivePath, QStringLiteral("rar") };
        ex.destination = out.path();
        QVERIFY(m_engine->extract(ex, ctx).ok());
        const QString diff = test::compareTrees(tree, out.filePath(prefix));
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
        QVERIFY(m_engine->test(ex.archive, QString(), ctx).ok());
    }

    void passwordDataEncrypted()
    {
        if (!needRar()) return;
        const QString arc = makeEncrypted(false);
        OperationContext ctx;
        ArchiveListing l;
        const ArchiveRef ref { arc, QStringLiteral("rar") };
        // file data encrypted, names visible: listing works without a password
        QVERIFY(m_engine->list(ref, QString(), ctx, l).ok());
        QVERIFY(l.info.encryptedEntries && !l.info.encryptedHeaders);
        bool anyEnc = false;
        for (const ArchiveEntry &e : l.entries) anyEnc = anyEnc || (e.encrypted && !e.isDir);
        QVERIFY(anyEnc);
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = ref;
        ex.destination = out.path();
        QCOMPARE(m_engine->extract(ex, ctx).status, Status::PasswordRequired);
        QCOMPARE(m_engine->test(ref, QString(), ctx).status, Status::PasswordRequired);
        ex.password = QStringLiteral("wrong");
        QCOMPARE(m_engine->extract(ex, ctx).status, Status::WrongPassword);
        QCOMPARE(m_engine->test(ref, QStringLiteral("wrong"), ctx).status, Status::WrongPassword);
        ex.password = QStringLiteral("s3cret ✓");
        QTemporaryDir out2;
        ex.destination = out2.path();
        const Result r = m_engine->extract(ex, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY(test::compareTrees(m_encTree, out2.filePath(QStringLiteral("tree"))).isEmpty());
        QVERIFY(m_engine->test(ref, QStringLiteral("s3cret ✓"), ctx).ok());
    }

    void passwordHeaderEncrypted()
    {
        if (!needRar()) return;
        const QString arc = makeEncrypted(true);
        OperationContext ctx;
        ArchiveListing l;
        const ArchiveRef ref { arc, QStringLiteral("rar") };
        QCOMPARE(m_engine->list(ref, QString(), ctx, l).status, Status::PasswordRequired);
        QCOMPARE(m_engine->list(ref, QStringLiteral("nope"), ctx, l).status, Status::WrongPassword);
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = ref;
        ex.destination = out.path();
        QCOMPARE(m_engine->extract(ex, ctx).status, Status::PasswordRequired);
        QCOMPARE(m_engine->test(ref, QString(), ctx).status, Status::PasswordRequired);
        QCOMPARE(m_engine->test(ref, QStringLiteral("nope"), ctx).status, Status::WrongPassword);
        const Result r = m_engine->list(ref, QStringLiteral("s3cret ✓"), ctx, l);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY(l.info.encryptedEntries);
        QVERIFY(test::listingPaths(l).contains(QStringLiteral("tree/hello.txt")));
        ex.password = QStringLiteral("s3cret ✓");
        QVERIFY(m_engine->extract(ex, ctx).ok());
        QVERIFY(test::compareTrees(m_encTree, out.filePath(QStringLiteral("tree"))).isEmpty());
    }

    void createEncryptedViaEngine()
    {
        if (!needRar()) return;
        QTemporaryDir src;
        const QString tree = src.filePath(QStringLiteral("tree"));
        test::makeSampleTree(tree, {});
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(QStringLiteral("enc-engine.rar"));
        req.items = { { tree, QStringLiteral("tree") } };
        req.options.password = QStringLiteral("pw1");
        req.options.encryptHeaders = true;
        OperationContext ctx;
        QVERIFY(m_engine->create(req, ctx).ok());
        ArchiveListing l;
        const ArchiveRef ref { req.archivePath, QStringLiteral("rar") };
        QCOMPARE(m_engine->list(ref, QString(), ctx, l).status, Status::PasswordRequired);
        QVERIFY(m_engine->list(ref, QStringLiteral("pw1"), ctx, l).ok());
        // update an encrypted archive: delete + add with the same password
        UpdateRequest up;
        up.archive = ref;
        up.password = QStringLiteral("pw1");
        up.deletes = { QStringLiteral("tree/hello.txt") };
        QVERIFY2(m_engine->update(up, ctx).ok(), "update encrypted");
        QVERIFY(m_engine->list(ref, QStringLiteral("pw1"), ctx, l).ok());
        QVERIFY(!test::listingPaths(l).contains(QStringLiteral("tree/hello.txt")));
    }

    void volumes()
    {
        if (!needRar()) return;
        QTemporaryDir src;
        const QString tree = src.filePath(QStringLiteral("tree"));
        test::TreeOptions to; to.largeFile = true;
        test::makeSampleTree(tree, to);
        QTemporaryDir outDir;
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = outDir.filePath(QStringLiteral("vol.rar"));
        req.items = { { tree, QStringLiteral("tree") } };
        req.options.level = 0;
        req.options.volumeSize = 700000;
        OperationContext ctx;
        const Result r = m_engine->create(req, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        const QStringList parts = QDir(outDir.path()).entryList({ QStringLiteral("vol.part*.rar") }, QDir::Files, QDir::Name);
        QVERIFY2(parts.size() >= 4, qPrintable(parts.join(',')));
        const QString first = outDir.filePath(parts.first());
        ArchiveListing l;
        const Result lr = m_engine->list({ first, QStringLiteral("rar") }, QString(), ctx, l);
        QVERIFY2(lr.ok(), qPrintable(lr.message + lr.details));
        QVERIFY(l.info.multiVolume);
        QCOMPARE(l.info.volumes.size(), parts.size());
        qint64 total = 0;
        for (const QString &p : parts) total += QFileInfo(outDir.filePath(p)).size();
        QCOMPARE(l.info.physicalSize, total);
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = { first, QStringLiteral("rar") };
        ex.destination = out.path();
        QVERIFY(m_engine->extract(ex, ctx).ok());
        QVERIFY(test::compareTrees(tree, out.filePath(QStringLiteral("tree"))).isEmpty());
        // a cancelled volume creation leaves no part files behind
        CreateRequest c2 = req;
        c2.archivePath = outDir.filePath(QStringLiteral("cancel.rar"));
        OperationContext cctx;
        cctx.cancel();
        QCOMPARE(m_engine->create(c2, cctx).status, Status::Cancelled);
        QVERIFY(QDir(outDir.path()).entryList({ QStringLiteral("cancel*") }, QDir::Files).isEmpty());
    }

    void commentAndRecoveryRecord()
    {
        if (!needRar()) return;
        QTemporaryDir src;
        const QString tree = src.filePath(QStringLiteral("tree"));
        test::makeSampleTree(tree, {});
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(QStringLiteral("cmt.rar"));
        req.items = { { tree, QStringLiteral("tree") } };
        req.options.comment = QStringLiteral("line one\nline two: with colon");
        OperationContext ctx;
        QVERIFY(m_engine->create(req, ctx).ok());
        ArchiveListing l;
        QVERIFY(m_engine->list({ req.archivePath, QStringLiteral("rar") }, QString(), ctx, l).ok());
        QVERIFY2(l.info.comment.contains(QStringLiteral("line one")) && l.info.comment.contains(QStringLiteral("with colon")),
                 qPrintable(l.info.comment));
        for (const ArchiveEntry &e : l.entries) QVERIFY2(e.path != QLatin1String("CMT") && e.path != QLatin1String("QO"), "service block leaked");
        // recovery record: -rr is not part of CompressionOptions, so build the archive directly
        const QString rr = m_dir.filePath(QStringLiteral("rr.rar"));
        QProcess p;
        p.setWorkingDirectory(src.path());
        p.start(test::tool(QStringLiteral("rar")), { QStringLiteral("a"), QStringLiteral("-idc"), QStringLiteral("-y"), QStringLiteral("-rr3"),
                                                     QStringLiteral("-r"), rr, QStringLiteral("tree") });
        QVERIFY(p.waitForFinished(30000));
        QVERIFY(m_engine->list({ rr, QStringLiteral("rar") }, QString(), ctx, l).ok());
        QVERIFY(l.info.hasRecoveryRecord);
        QVERIFY(!test::listingPaths(l).contains(QStringLiteral("RR")));
    }

    void rar4Listing()
    {
        if (!needRar()) return;
        QProcess p;
        const QString arc = m_dir.filePath(QStringLiteral("old.rar"));
        p.setWorkingDirectory(m_dir.path());
        p.start(test::tool(QStringLiteral("rar")), { QStringLiteral("a"), QStringLiteral("-idc"), QStringLiteral("-y"), QStringLiteral("-ma4"),
                                                     arc, QStringLiteral("sample.rar") });
        QVERIFY(p.waitForFinished(30000));
        if (p.exitCode() != 0)
            QSKIP("this rar version cannot create RAR 4 archives (-ma4 is unknown)");
        OperationContext ctx;
        ArchiveListing l;
        QVERIFY(m_engine->list({ arc, QStringLiteral("rar") }, QString(), ctx, l).ok());
        QVERIFY(l.info.formatName.contains(QStringLiteral("RAR 4")));
    }

    void updateOperations()
    {
        if (!needRar()) return;
        QTemporaryDir src;
        const QString tree = src.filePath(QStringLiteral("tree"));
        test::makeSampleTree(tree, {});
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(QStringLiteral("upd.rar"));
        req.items = { { tree, QStringLiteral("tree") } };
        OperationContext ctx;
        QVERIFY(m_engine->create(req, ctx).ok());
        QFile nf(src.filePath(QStringLiteral("new file.txt")));
        QVERIFY(nf.open(QIODevice::WriteOnly)); nf.write("new content\n"); nf.close();
        UpdateRequest up;
        up.archive = { req.archivePath, QStringLiteral("rar") };
        up.deletes = { QStringLiteral("tree/hello.txt"), QStringLiteral("tree/docs/nested") };
        up.renames = { { QStringLiteral("tree/with space.txt"), QStringLiteral("tree/renamed.txt") },
                       { QStringLiteral("tree/docs"), QStringLiteral("tree/documents") } };
        up.newFolders = { QStringLiteral("tree/brand-new") };
        up.adds = { { nf.fileName(), QStringLiteral("tree/added/new file.txt") }, { nf.fileName(), QStringLiteral("top.txt") } };
        const Result r = m_engine->update(up, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        ArchiveListing l;
        QVERIFY(m_engine->list(up.archive, QString(), ctx, l).ok());
        const QSet<QString> p = test::listingPaths(l);
        QVERIFY(!p.contains(QStringLiteral("tree/hello.txt")));
        QVERIFY(!p.contains(QStringLiteral("tree/docs/readme.md")) && p.contains(QStringLiteral("tree/documents/readme.md")));
        QVERIFY(!p.contains(QStringLiteral("tree/documents/nested/notes.txt")));
        QVERIFY(p.contains(QStringLiteral("tree/renamed.txt")) && !p.contains(QStringLiteral("tree/with space.txt")));
        QVERIFY(p.contains(QStringLiteral("tree/brand-new")));
        QVERIFY(p.contains(QStringLiteral("tree/added/new file.txt")) && p.contains(QStringLiteral("top.txt")));
        QVERIFY(m_engine->test(up.archive, QString(), ctx).ok());
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = up.archive;
        ex.destination = out.path();
        QVERIFY(m_engine->extract(ex, ctx).ok());
        QVERIFY(QFileInfo(out.filePath(QStringLiteral("tree/brand-new"))).isDir());
        QCOMPARE(slurp(out.filePath(QStringLiteral("tree/added/new file.txt"))), QByteArray("new content\n"));
        // replacing an existing entry
        QFile::remove(nf.fileName());
        QVERIFY(nf.open(QIODevice::WriteOnly)); nf.write("v2\n"); nf.close();
        UpdateRequest rep;
        rep.archive = up.archive;
        rep.adds = { { nf.fileName(), QStringLiteral("top.txt") } };
        QVERIFY(m_engine->update(rep, ctx).ok());
        QTemporaryDir out2;
        ex.destination = out2.path();
        ex.entries = { QStringLiteral("top.txt") };
        QVERIFY(m_engine->extract(ex, ctx).ok());
        QCOMPARE(slurp(out2.filePath(QStringLiteral("top.txt"))), QByteArray("v2\n"));
    }

private:
    QString m_encTree;
    static QByteArray slurp(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
    bool needRar()
    {
        if (test::tool(QStringLiteral("rar")).isEmpty() || !haveUnrar()) {
            QTest::qSkip("proprietary `rar` not found (set QINDAARCHIVE_TOOL_RAR=/path/to/rar)", __FILE__, __LINE__);
            return false;
        }
        return true;
    }
    // Archive of the sample tree made through the engine with password "s3cret ✓".
    QString makeEncrypted(bool headers)
    {
        static QTemporaryDir treeDir;
        m_encTree = treeDir.filePath(QStringLiteral("tree"));
        if (!QFileInfo::exists(m_encTree)) test::makeSampleTree(m_encTree, {});
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(headers ? QStringLiteral("enc-h.rar") : QStringLiteral("enc-d.rar"));
        req.items = { { m_encTree, QStringLiteral("tree") } };
        req.options.password = QStringLiteral("s3cret ✓");
        req.options.encryptHeaders = headers;
        OperationContext ctx;
        const Result r = m_engine->create(req, ctx);
        if (!r.ok()) qWarning("create failed: %s %s", qPrintable(r.message), qPrintable(r.details));
        return req.archivePath;
    }
};

QTEST_GUILESS_MAIN(TestEngineRarWrite)
#include "tst_engine_rar_write.moc"
