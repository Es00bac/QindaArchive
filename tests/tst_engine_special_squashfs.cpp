// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/special_parsers.h"
#include "tst_engine_special_common.h"

using namespace qa;
using namespace qa::test;

class TestSquashfs : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine = special::createSquashfsEngine();
    bool have() const { return m_engine->probe().available; }
    bool haveMk() const { return !tool(QStringLiteral("mksquashfs")).isEmpty(); }
    sp::Suite suite() const
    {
        sp::Suite s;
        s.engine = m_engine.get();
        s.formatId = QStringLiteral("squashfs");
        s.ext = QStringLiteral("squashfs");
        s.cmp.times = true;
        s.canDelete = false;
        return s;
    }
private slots:
    void probeAndCapabilities()
    {
        const EngineStatus st = m_engine->probe();
        if (!st.available) {
            QVERIFY(st.missingHint.contains(QStringLiteral("sys-fs/squashfs-tools")));
            QSKIP("unsquashfs not installed");
        }
        QVERIFY(!st.version.isEmpty());
        const Capabilities c = m_engine->capabilities(QStringLiteral("squashfs"));
        QVERIFY(c.testFlag(Capability::Create) && c.testFlag(Capability::Add) && c.testFlag(Capability::Extract));
        QVERIFY(!c.testFlag(Capability::Delete) && !c.testFlag(Capability::Rename) && !c.testFlag(Capability::ReadPassword));
        const Capabilities a = m_engine->capabilities(QStringLiteral("appimage"));
        QVERIFY(a.testFlag(Capability::List) && a.testFlag(Capability::Extract) && !a.testFlag(Capability::Create));
        QCOMPARE(m_engine->capabilities(QStringLiteral("zip")), Capabilities(Capability::None));
    }

    void parser()
    {
        const QString text = QString::fromUtf8(
            "drwxr-xr-x 1000/1000               138 2026-11-08 18:17:19 squashfs-root\n"
            "drwxr-xr-x 1000/1000                 3 2026-11-08 18:13:45 squashfs-root/empty-dir\n"
            "-rw-r--r-- 1000/1000                12 2026-11-08 18:16:11 squashfs-root/hello.txt\n"
            "lrwxrwxrwx 1000/1000                 9 2026-11-08 18:13:45 squashfs-root/link -> hello.txt\n"
            "-rwsr-xr-x 0/0                       2 2026-11-08 18:13:45 squashfs-root/with space/\xc3\xbcn\xc3\xaf \xe2\x9c\x93.sh\n"
            "crw-rw-rw- 0/0                   1,3 2026-11-08 18:13:45 squashfs-root/dev/null\n");
        const QList<ArchiveEntry> e = special::parseSquashfsListing(text);
        QCOMPARE(e.size(), 5);
        QCOMPARE(e[0].path, QStringLiteral("empty-dir"));
        QVERIFY(e[0].isDir);
        QCOMPARE(e[1].size, 12);
        QCOMPARE(e[1].modified, QDateTime(QDate(2026, 11, 8), QTime(18, 16, 11), QTimeZone::UTC));
        QVERIFY(e[2].isSymlink);
        QCOMPARE(e[2].linkTarget, QStringLiteral("hello.txt"));
        QCOMPARE(e[3].path, QString::fromUtf8("with space/\xc3\xbcn\xc3\xaf \xe2\x9c\x93.sh"));
        QCOMPARE(e[3].mode & 07777, 04755u);
        QCOMPARE(e[4].path, QStringLiteral("dev/null"));
        QCOMPARE(e[4].mode & 0170000, 0020000u);
    }

    void roundTrip_data()
    {
        QTest::addColumn<QString>("method");
        QTest::addColumn<int>("level");
        QTest::newRow("default") << QString() << -1;
        QTest::newRow("xz") << QStringLiteral("xz") << -1;
        QTest::newRow("zstd") << QStringLiteral("zstd") << 7;
        QTest::newRow("gzip") << QStringLiteral("gzip") << 3;
        QTest::newRow("lz4") << QStringLiteral("lz4") << 9;
        QTest::newRow("lzma") << QStringLiteral("lzma") << -1;
        QTest::newRow("store") << QStringLiteral("gzip") << 0;
    }
    void roundTrip()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QFETCH(QString, method);
        QFETCH(int, level);
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.method = method;
        s.options.level = level;
        s.options.threads = 2;
        QString archive;
        const QString err = sp::suiteRoundTrip(s, tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, { archive, QStringLiteral("squashfs") }, l).ok());
        QCOMPARE(l.info.method, method.isEmpty() ? QStringLiteral("xz") : method);
        QCOMPARE(l.info.formatName, QStringLiteral("SquashFS"));
    }

    void unavailableCompressorIsUnsupported()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        sp::writeFile(tmp.path() + QStringLiteral("/s/a.txt"), "a");
        CreateRequest cr;
        cr.archivePath = tmp.path() + QStringLiteral("/x.squashfs");
        cr.formatId = QStringLiteral("squashfs");
        cr.items = sp::topItems(tmp.path() + QStringLiteral("/s"));
        cr.options.method = QStringLiteral("lzo");
        OperationContext ctx;
        const Result r = m_engine->create(cr, ctx);
        if (r.ok())
            QSKIP("this mksquashfs supports lzo");
        QCOMPARE(r.status, Status::Unsupported);
        QVERIFY(!QFileInfo::exists(cr.archivePath));
    }

    void singleDirectorySourceKeepsItsName()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        const QString src = tmp.path() + QStringLiteral("/tree");
        makeSampleTree(src);
        CreateRequest cr;
        cr.archivePath = tmp.path() + QStringLiteral("/one.squashfs");
        cr.formatId = QStringLiteral("squashfs");
        cr.items = { SourceItem { src, QStringLiteral("tree") } };
        OperationContext ctx;
        QVERIFY(m_engine->create(cr, ctx).ok());
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, { cr.archivePath, QStringLiteral("squashfs") }, l).ok());
        QVERIFY(listingPaths(l).contains(QStringLiteral("tree/hello.txt")));
        QVERIFY(!listingPaths(l).contains(QStringLiteral("hello.txt")));
    }

    void prefixedCreate()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        const QString err = sp::suitePrefixCreate(suite(), tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void appendAndRefusals()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        const ArchiveRef ref { archive, QStringLiteral("squashfs") };
        UpdateRequest u;
        u.archive = ref;
        OperationContext ctx;
        // pure additions (incl. prefixed + new folder) work and keep the compressor
        sp::writeFile(tmp.path() + QStringLiteral("/mod/new file.txt"), "brand new\n");
        sp::writeFile(tmp.path() + QStringLiteral("/mod2/leaf.txt"), "prefixed\n");
        u.adds = { SourceItem { tmp.path() + QStringLiteral("/mod/new file.txt"), QStringLiteral("new file.txt") },
                   SourceItem { tmp.path() + QStringLiteral("/mod2/leaf.txt"), QStringLiteral("docs/more/leaf.txt") } };
        u.newFolders = { QStringLiteral("made/dir") };
        const Result r = m_engine->update(u, ctx);
        QVERIFY2(r.ok(), qPrintable(sp::describe(r)));
        const QString dest = tmp.path() + QStringLiteral("/after");
        QVERIFY(sp::extractTo(*m_engine, ref, dest).ok());
        QCOMPARE(sp::readAll(dest + QStringLiteral("/new file.txt")), QByteArray("brand new\n"));
        QCOMPARE(sp::readAll(dest + QStringLiteral("/docs/more/leaf.txt")), QByteArray("prefixed\n"));
        QCOMPARE(sp::readAll(dest + QStringLiteral("/docs/readme.md")), sp::readAll(tmp.path() + QStringLiteral("/src/docs/readme.md")));
        QVERIFY(QFileInfo(dest + QStringLiteral("/made/dir")).isDir());
        QVERIFY2(r.warnings.join(QLatin1Char(' ')).contains(QStringLiteral("rewritten")), "adding into an existing folder rewrites the image");
        // delete / rename are not offered
        UpdateRequest d;
        d.archive = ref;
        d.deletes = { QStringLiteral("hello.txt") };
        QCOMPARE(m_engine->update(d, ctx).status, Status::Unsupported);
        // no recovery files dropped into the working directory
        QVERIFY(QDir::current().entryList({ QStringLiteral("squashfs_recovery_*") }).isEmpty());
    }

    void replaceRewritesImage()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.method = QStringLiteral("zstd");
        QString archive;
        QString err = sp::suiteRoundTrip(s, tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        sp::writeFile(tmp.path() + QStringLiteral("/mod/hello.txt"), "changed hello, longer than before\n");
        UpdateRequest u;
        u.archive = { archive, QStringLiteral("squashfs") };
        u.adds = { SourceItem { tmp.path() + QStringLiteral("/mod/hello.txt"), QStringLiteral("hello.txt") } };
        OperationContext ctx;
        const Result r = m_engine->update(u, ctx);
        QVERIFY2(r.ok(), qPrintable(sp::describe(r)));
        QVERIFY(!r.warnings.isEmpty());
        const QString dest = tmp.path() + QStringLiteral("/after");
        QVERIFY(sp::extractTo(*m_engine, u.archive, dest).ok());
        QCOMPARE(sp::readAll(dest + QStringLiteral("/hello.txt")), sp::readAll(tmp.path() + QStringLiteral("/mod/hello.txt")));
        QCOMPARE(sp::readAll(dest + QStringLiteral("/docs/readme.md")), sp::readAll(tmp.path() + QStringLiteral("/src/docs/readme.md")));
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, u.archive, l).ok());
        QCOMPARE(l.info.method, QStringLiteral("zstd"));  // compressor kept
        QVERIFY(!listingPaths(l).contains(QStringLiteral("hello.txt_1")));
        QVERIFY(QDir(tmp.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).filter(QStringLiteral(".qa-")).isEmpty());
    }

    void cancellation()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteCancelled(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        TreeOptions big;
        big.largeFile = true;
        const QString src = tmp.path() + QStringLiteral("/big");
        makeSampleTree(src, big);
        const QString target = tmp.path() + QStringLiteral("/slow.squashfs");
        CreateRequest cr;
        cr.archivePath = target;
        cr.formatId = QStringLiteral("squashfs");
        cr.items = sp::topItems(src);
        cr.options.method = QStringLiteral("xz");
        cr.options.threads = 1;
        const Result r = sp::runCancelledLater(60, [&](OperationContext &ctx) { return m_engine->create(cr, ctx); });
        QCOMPARE(r.status, Status::Cancelled);
        QVERIFY(!QFileInfo::exists(target));
        for (const QString &n : QDir(tmp.path()).entryList(QDir::Files | QDir::Hidden))
            QVERIFY2(!n.contains(QStringLiteral(".qa-")), qPrintable(n));
    }

    void progressIsReported()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        TreeOptions big;
        big.largeFile = true;
        makeSampleTree(tmp.path() + QStringLiteral("/src"), big);
        CreateRequest cr;
        cr.archivePath = tmp.path() + QStringLiteral("/p.squashfs");
        cr.formatId = QStringLiteral("squashfs");
        cr.items = sp::topItems(tmp.path() + QStringLiteral("/src"));
        cr.options.method = QStringLiteral("gzip");
        OperationContext ctx;
        QVERIFY(m_engine->create(cr, ctx).ok());
        QCOMPARE(ctx.fraction(), 1.0);
        OperationContext xc;
        ExtractRequest xr;
        xr.archive = { cr.archivePath, QStringLiteral("squashfs") };
        xr.destination = tmp.path() + QStringLiteral("/out");
        QDir().mkpath(xr.destination);
        QVERIFY(m_engine->extract(xr, xc).ok());
        QCOMPARE(xc.fraction(), 1.0);
        QCOMPARE(xc.phase(), QStringLiteral("Extracting"));
    }

    void corruptAndMissing()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.method = QStringLiteral("gzip");
        QString archive;
        QVERIFY(sp::suiteRoundTrip(s, tmp.path(), &archive).isEmpty());
        QByteArray data = sp::readAll(archive);
        // AGENT-NOTE: squashfs has no checksums for stored (incompressible) blocks; damage a compressed one
        for (int i = 0; i < 40; ++i)
            data[100 + i] = char(data[100 + i] ^ 0xA5);
        const QString bad = tmp.path() + QStringLiteral("/bad.squashfs");
        sp::writeFile(bad, data);
        OperationContext ctx;
        const Result r = m_engine->test({ bad, QStringLiteral("squashfs") }, {}, ctx);
        QVERIFY2(r.status == Status::Corrupt || r.status == Status::Failed, qPrintable(sp::describe(r)));
        QVERIFY(!r.ok());
        const QString junk = tmp.path() + QStringLiteral("/junk.squashfs");
        sp::writeFile(junk, QByteArray(3000, 'q'));
        ArchiveListing l;
        QCOMPARE(sp::listArchive(*m_engine, { junk, QStringLiteral("squashfs") }, l).status, Status::Unsupported);
        QCOMPARE(sp::listArchive(*m_engine, { tmp.path() + QStringLiteral("/none.squashfs"), QStringLiteral("squashfs") }, l).status,
                 Status::NotFound);
    }

    void fakeAppImage()
    {
        if (!have() || !haveMk()) QSKIP("squashfs-tools not installed");
        const QString elf = tool(QStringLiteral("true"));
        if (elf.isEmpty()) QSKIP("no ELF binary to use as AppImage runtime");
        QTemporaryDir tmp;
        QString image;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &image);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        const QByteArray runtime = sp::readAll(QFileInfo(elf).canonicalFilePath());
        const QString app = tmp.path() + QStringLiteral("/Fake-x86_64.AppImage");
        sp::writeFile(app, runtime + sp::readAll(image));
        QCOMPARE(special::appImageOffset(app), qint64(runtime.size()));
        const ArchiveRef ref { app, QStringLiteral("appimage") };
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, ref, l).ok());
        QVERIFY(listingPaths(l).contains(QStringLiteral("docs/readme.md")));
        QCOMPARE(l.info.formatName, QStringLiteral("AppImage (SquashFS)"));
        const QString dest = tmp.path() + QStringLiteral("/app-out");
        QVERIFY(sp::extractTo(*m_engine, ref, dest, { QStringLiteral("docs/readme.md") }).ok());
        QCOMPARE(sp::readAll(dest + QStringLiteral("/docs/readme.md")), sp::readAll(tmp.path() + QStringLiteral("/src/docs/readme.md")));
        OperationContext ctx;
        QVERIFY(m_engine->test(ref, {}, ctx).ok());
        // padding between the ELF end and the payload is tolerated
        const QString padded = tmp.path() + QStringLiteral("/Padded.AppImage");
        sp::writeFile(padded, runtime + QByteArray(100, '\0') + sp::readAll(image));
        QCOMPARE(special::appImageOffset(padded), qint64(runtime.size() + 100));
        // not an AppImage (plain text): offset unknown, engine says Unsupported so 7z/libarchive can try
        const QString text = tmp.path() + QStringLiteral("/plain.AppImage");
        sp::writeFile(text, QByteArray(500, 'x'));
        QCOMPARE(special::appImageOffset(text), qint64(-1));
        QCOMPARE(sp::listArchive(*m_engine, { text, QStringLiteral("appimage") }, l).status, Status::Unsupported);
    }

    void realAppImageIfPresent()
    {
        if (!have()) QSKIP("unsquashfs not installed");
        const QString path = QDir::homePath() + QStringLiteral("/Applications/WowUp-CF-2.20.0.AppImage");
        if (!QFileInfo::exists(path)) QSKIP("no real AppImage on this machine");
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, { path, QStringLiteral("appimage") }, l).ok());
        QVERIFY(listingPaths(l).contains(QStringLiteral("AppRun")));
        const ArchiveEntry *icon = sp::findEntry(l, QStringLiteral(".DirIcon"));
        QVERIFY(icon && icon->isSymlink);
        QVERIFY(l.info.extra.value(QStringLiteral("payloadOffset")).toLongLong() > 0);
    }

    void missingTool()
    {
        qputenv("QINDAARCHIVE_TOOL_UNSQUASHFS", "none");
        auto engine = special::createSquashfsEngine();
        const EngineStatus st = engine->probe();
        QVERIFY(!st.available);
        QVERIFY(st.missingHint.contains(QStringLiteral("sys-fs/squashfs-tools")));
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(engine->list({ QStringLiteral("/x.sqfs"), QStringLiteral("squashfs") }, {}, ctx, l).status, Status::ToolMissing);
        qunsetenv("QINDAARCHIVE_TOOL_UNSQUASHFS");
    }
};

QTEST_GUILESS_MAIN(TestSquashfs)
#include "tst_engine_special_squashfs.moc"
