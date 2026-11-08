// SPDX-License-Identifier: LGPL-3.0-or-later
// Tests for the unace, zoo, cabextract and gcab engines. Round trips use the real creators
// (zoo, gcab); ACE has no creator and no sample, so only its parser (hand-written sample text)
// and error paths are covered and live extraction is skipped.
#include "engines/engine_factories.h"
#include "engines/legacy_internal.h"
#include "test_support.h"
#include <QDirIterator>
#include <QtTest>

using namespace qa;

namespace {

const char *kZoo =
    "Archive t.zoo:\nLength    CF  Size Now  Date      Time\n--------  --- --------  --------- --------\n"
    "       4   0%        4   8 Nov 26 11:01:38   2a8e   755 hello.txt\n"
    "       2   0%        2   8 Nov 26 11:01:38   c7aa   644 sub/deep/file.txt\n"
    "       3  40%        2   1 Feb 99 09:00:00   8b2f   644 with space.txt\n"
    "--------  --- --------  --------- --------\n       9   0%        8     3 files\n";

const char *kCabextract =
    "Viewing cabinet: t.cab\n File size | Date       Time     | Name\n-----------+---------------------+-------------\n"
    "         3 | 08.11.2026 18:01:38 | with space.txt\n         2 | 08.11.2026 18:01:38 | sub/deep/file.txt\n\nAll done, no errors.\n";

const char *kGcab =
    "with space.txt 3 2026-11-08 11:01:38 0x20\nsub\\deep\\file.txt 2 2026-11-08 11:01:38 0x20\n"
    "\xC3\xBCn\xC3\xAF.txt 2 2026-11-08 11:01:38 0xA0\n";

// AGENT-NOTE: hand-written; layout inferred from the unace 2.5 binary's format strings.
const char *kUnace =
    "UNACE v2.5     Copyright by ACE Compression Software\n\nProcessing archive: x.ace\n\n"
    "  Date    Time     Packed      Size  Ratio  File\n\n"
    " 08.11.26 11:01       120       400   30%  docs\\a b.txt\n"
    " 01.02.99 09:00 *      50        50  100%  secret.bin\n\n";

QList<SourceItem> topLevelItems(const QString &root)
{
    QList<SourceItem> items;
    for (const QFileInfo &fi : QDir(root).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name))
        items.append({ fi.absoluteFilePath(), fi.fileName() });
    return items;
}

Engine *byId(const std::vector<std::unique_ptr<Engine>> &v, const QString &id)
{
    for (const auto &e : v) if (e->id() == id) return e.get();
    return nullptr;
}

QByteArray slurp(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }

} // namespace

class TestEngineLegacy : public QObject {
    Q_OBJECT
    std::vector<std::unique_ptr<Engine>> m_engines;
    Engine *zoo = nullptr, *unace = nullptr, *cabextract = nullptr, *gcab = nullptr;
    test::CompareOptions m_cmp;

    bool have(Engine *e) { return e && e->probe().available; }
    void roundTrip(Engine *creator, Engine *reader, const QString &fmt, const QString &ext);

private slots:
    void initTestCase()
    {
        m_engines = createLegacyToolEngines();
        zoo = byId(m_engines, "zoo"); unace = byId(m_engines, "unace");
        cabextract = byId(m_engines, "cabextract"); gcab = byId(m_engines, "gcab");
        QVERIFY(zoo && unace && cabextract && gcab);
        QCOMPARE(m_engines.size(), size_t(4));
        m_cmp.symlinks = false;   // zoo and cabinets store link targets as plain files
        m_cmp.emptyDirs = false;  // neither format can store empty folders
    }

    void parsers()
    {
        auto z = legacy::parseZooListing(QString::fromUtf8(kZoo));
        QVERIFY(z.sawHeader);
        QCOMPARE(z.entries.size(), 3);
        QCOMPARE(z.entries[0].path, QStringLiteral("hello.txt"));
        QCOMPARE(z.entries[0].mode & 0777u, 0755u);
        QCOMPARE(z.entries[0].crc, QStringLiteral("2A8E"));
        QCOMPARE(z.entries[1].path, QStringLiteral("sub/deep/file.txt"));
        QCOMPARE(z.entries[2].modified.date(), QDate(1999, 2, 1));
        QCOMPARE(z.entries[2].packedSize, qint64(2));
        QCOMPARE(z.entries[0].modified.date(), QDate(2026, 11, 8));

        auto c = legacy::parseCabextractListing(QString::fromUtf8(kCabextract));
        QCOMPARE(c.entries.size(), 2);
        QCOMPARE(c.entries[1].path, QStringLiteral("sub/deep/file.txt"));
        QCOMPARE(c.entries[0].size, qint64(3));

        QStringList raw;
        auto g = legacy::parseGcabListing(QString::fromUtf8(kGcab), &raw);
        QCOMPARE(g.entries.size(), 3);
        QCOMPARE(g.entries[1].path, QStringLiteral("sub/deep/file.txt"));
        QCOMPARE(raw[1], QStringLiteral("sub\\deep\\file.txt"));
        QCOMPARE(g.entries[2].path, QString::fromUtf8("\xC3\xBCn\xC3\xAF.txt"));
        QCOMPARE(g.entries[0].attributes, QStringLiteral("A"));

        auto a = legacy::parseUnaceListing(QString::fromUtf8(kUnace));
        QVERIFY(a.sawHeader);
        QCOMPARE(a.entries.size(), 2);
        QCOMPARE(a.entries[0].path, QStringLiteral("docs/a b.txt"));
        QCOMPARE(a.entries[0].size, qint64(400));
        QCOMPARE(a.entries[0].packedSize, qint64(120));
        QVERIFY(!a.entries[0].encrypted);
        QVERIFY(a.entries[1].encrypted && a.encrypted);
    }

    void errorMapping()
    {
        using S = Status;
        QCOMPARE(legacy::mapZooOutput(1, "Zoo:  WARNING:  Archive header failed consistency check.\nZoo: a -- extracted", "").status, S::Ok);
        QCOMPARE(legacy::mapZooOutput(1, "Zoo:  FATAL:  Archive header failed consistency check.", "").status, S::Failed);
        QCOMPARE(legacy::mapZooOutput(1, "Zoo:  ERROR:  Could not open x.zoo.", "").status, S::NotFound);
        QCOMPARE(legacy::mapZooOutput(1, "Zoo:  FATAL:  ZOO chain structure is corrupted", "").status, S::Corrupt);
        QCOMPARE(legacy::mapZooOutput(1, "Zoo:  ERROR:  Archive g.zoo:  Invalid or corrupted archive.", "").status, S::Unsupported);
        QCOMPARE(legacy::mapCabOutput(1, "bad.cab: no valid cabinets found", "cabextract", "").status, S::Unsupported);
        QCOMPARE(legacy::mapCabOutput(1, "file possibly truncated by 30 bytes", "cabextract", "").status, S::Corrupt);
        QCOMPARE(legacy::mapCabOutput(0, "", "gcab", "").status, S::Ok);
        QCOMPARE(legacy::mapUnaceOutput(0, "Got CRC check errors on 1 file.", false, "").status, S::Corrupt);
        QCOMPARE(legacy::mapUnaceOutput(0, "", false, "").status, S::Ok);
    }

    void capabilityHonesty()
    {
        for (Engine *e : { zoo, unace, cabextract, gcab }) {
            const EngineStatus st = e->probe();
            QVERIFY2(st.available || !st.missingHint.isEmpty(), qPrintable(e->id()));
            QCOMPARE(e->capabilities(QStringLiteral("zip")), Capabilities(Capability::None));
        }
        if (have(zoo)) {
            const Capabilities c = zoo->capabilities(QStringLiteral("zoo"));
            QVERIFY(c.testFlag(Capability::Create) && c.testFlag(Capability::Delete) && c.testFlag(Capability::Rename));
            QVERIFY(!c.testFlag(Capability::Encrypt) && !c.testFlag(Capability::Volumes));
        }
        if (have(unace)) {
            const Capabilities c = unace->capabilities(QStringLiteral("ace"));
            QVERIFY(c.testFlag(Capability::Extract) && !c.testFlag(Capability::Create));
        }
        if (have(cabextract)) QVERIFY(!cabextract->capabilities(QStringLiteral("cab")).testFlag(Capability::Create));
        if (have(gcab)) {
            const Capabilities c = gcab->capabilities(QStringLiteral("cab"));
            QVERIFY(c.testFlag(Capability::Create) && !c.testFlag(Capability::Encrypt) && !c.testFlag(Capability::Volumes));
        }
    }

    void zooRoundTrip()
    {
        if (!have(zoo)) QSKIP("zoo not installed");
        roundTrip(zoo, zoo, QStringLiteral("zoo"), QStringLiteral("zoo"));
    }
    void cabRoundTripCabextract()
    {
        if (!have(gcab) || !have(cabextract)) QSKIP("gcab/cabextract not installed");
        roundTrip(gcab, cabextract, QStringLiteral("cab"), QStringLiteral("cab"));
    }
    void cabRoundTripGcab()
    {
        if (!have(gcab)) QSKIP("gcab not installed");
        roundTrip(gcab, gcab, QStringLiteral("cab"), QStringLiteral("cab"));
    }

    void zooSelectionTestAndCorruption()
    {
        if (!have(zoo)) QSKIP("zoo not installed");
        QTemporaryDir d;
        test::makeSampleTree(d.filePath(QStringLiteral("t")), {});
        CreateRequest cr;
        cr.formatId = QStringLiteral("zoo");
        cr.archivePath = d.filePath(QStringLiteral("a.zoo"));
        cr.items = topLevelItems(d.filePath(QStringLiteral("t")));
        OperationContext ctx;
        QVERIFY(zoo->create(cr, ctx).ok());
        QVERIFY(zoo->test({ cr.archivePath, QStringLiteral("zoo") }, QString(), ctx).ok());

        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = { cr.archivePath, QStringLiteral("zoo") };
        ex.destination = out.path();
        ex.entries = { QStringLiteral("docs"), QStringLiteral("docs/nested"), QStringLiteral("docs/nested/deep"), QStringLiteral("docs/nested/deep/data.bin"), QStringLiteral("with space.txt") };
        ArchiveListing l;
        QVERIFY(zoo->list(ex.archive, QString(), ctx, l).ok());
        QVERIFY(test::listingPaths(l).contains(QString::fromUtf8("ünïcødé ✓.txt")));
        const Result r = zoo->extract(ex, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY(QFileInfo(out.filePath(QStringLiteral("with space.txt"))).isFile());
        QVERIFY(!QFileInfo::exists(out.filePath(QStringLiteral("hello.txt"))));
        // wildcard characters cannot be matched literally by zoo: refuse so another engine can try
        ex.entries = { QStringLiteral("a*b") };
        QCOMPARE(zoo->extract(ex, ctx).status, Status::NotFound);   // not in the listing at all

        QByteArray bytes = slurp(cr.archivePath);
        QFile bad(d.filePath(QStringLiteral("bad.zoo")));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write(bytes.left(bytes.size() / 2));
        bad.close();
        QVERIFY(!zoo->test({ bad.fileName(), QStringLiteral("zoo") }, QString(), ctx).ok());
        QCOMPARE(zoo->list({ d.filePath(QStringLiteral("nope.zoo")), QString() }, QString(), ctx, l).status, Status::NotFound);
        QFile junk(d.filePath(QStringLiteral("junk.zoo")));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("not a zoo archive at all, just text\n");
        junk.close();
        QCOMPARE(zoo->list({ junk.fileName(), QString() }, QString(), ctx, l).status, Status::Unsupported);
    }

    void zooUpdate()
    {
        if (!have(zoo)) QSKIP("zoo not installed");
        QTemporaryDir d;
        test::makeSampleTree(d.filePath(QStringLiteral("t")), {});
        CreateRequest cr;
        cr.formatId = QStringLiteral("zoo");
        cr.archivePath = d.filePath(QStringLiteral("a.zoo"));
        cr.items = topLevelItems(d.filePath(QStringLiteral("t")));
        OperationContext ctx;
        QVERIFY(zoo->create(cr, ctx).ok());
        QFile nf(d.filePath(QStringLiteral("new.txt")));
        QVERIFY(nf.open(QIODevice::WriteOnly)); nf.write("brand new\n"); nf.close();
        UpdateRequest up;
        up.archive = { cr.archivePath, QStringLiteral("zoo") };
        up.deletes = { QStringLiteral("with space.txt"), QStringLiteral("docs/nested") };
        up.renames = { { QStringLiteral("hello.txt"), QStringLiteral("renamed/hi.txt") } };
        up.adds = { { nf.fileName(), QStringLiteral("added/new.txt") } };
        const Result r = zoo->update(up, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        ArchiveListing l;
        QVERIFY(zoo->list(up.archive, QString(), ctx, l).ok());
        const QSet<QString> p = test::listingPaths(l);
        QVERIFY(p.contains(QStringLiteral("renamed/hi.txt")) && p.contains(QStringLiteral("added/new.txt")));
        QVERIFY(!p.contains(QStringLiteral("hello.txt")) && !p.contains(QStringLiteral("with space.txt")));
        QVERIFY(!p.contains(QStringLiteral("docs/nested/deep/data.bin")) && p.contains(QStringLiteral("docs/readme.md")));
        QVERIFY(p.contains(QString::fromUtf8("ünïcødé ✓.txt")));
        QVERIFY(zoo->test(up.archive, QString(), ctx).ok());
        // empty folders cannot be stored
        UpdateRequest nf2 = up;
        nf2.deletes.clear(); nf2.renames.clear(); nf2.adds.clear();
        nf2.newFolders = { QStringLiteral("empty") };
        QCOMPARE(zoo->update(nf2, ctx).status, Status::Unsupported);
    }

    void cancellation()
    {
        QTemporaryDir d;
        test::TreeOptions to; to.largeFile = true;
        test::makeSampleTree(d.filePath(QStringLiteral("t")), to);
        for (Engine *e : { zoo, gcab }) {
            if (!have(e)) continue;
            const QString ext = e == zoo ? QStringLiteral("zoo") : QStringLiteral("cab");
            CreateRequest cr;
            cr.formatId = ext;
            cr.archivePath = d.filePath(QStringLiteral("c.") + ext);
            cr.items = topLevelItems(d.filePath(QStringLiteral("t")));
            OperationContext ctx;
            ctx.cancel();
            QCOMPARE(e->create(cr, ctx).status, Status::Cancelled);
            QVERIFY(!QFileInfo::exists(cr.archivePath));
            // no temp files left next to the target either
            QVERIFY2(QDir(d.path()).entryList({ QStringLiteral(".qa-*") }, QDir::Files | QDir::Hidden).isEmpty(), "temp file left");
        }
    }

    void gcabStoredAndPaths()
    {
        if (!have(gcab) || !have(cabextract)) QSKIP("gcab/cabextract not installed");
        QTemporaryDir d;
        const QString src = d.filePath(QStringLiteral("s"));
        QDir().mkpath(src + QStringLiteral("/sub/deep"));
        QFile f(src + QStringLiteral("/sub/deep/f.txt"));
        QVERIFY(f.open(QIODevice::WriteOnly)); f.write(QByteArray(4000, 'a')); f.close();
        CreateRequest cr;
        cr.formatId = QStringLiteral("cab");
        cr.archivePath = d.filePath(QStringLiteral("z.cab"));
        cr.items = { { src + QStringLiteral("/sub"), QStringLiteral("pre/fix/sub") } };   // archivePath with prefix
        cr.options.password = QStringLiteral("x");
        cr.options.level = 0;
        OperationContext ctx;
        const Result r = gcab->create(cr, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY(!r.warnings.isEmpty());   // the password was ignored, and says so
        ArchiveListing l;
        QVERIFY(cabextract->list({ cr.archivePath, QStringLiteral("cab") }, QString(), ctx, l).ok());
        QCOMPARE(test::listingPaths(l), QSet<QString>{ QStringLiteral("pre/fix/sub/deep/f.txt") });
        QVERIFY(QFileInfo(cr.archivePath).size() > 4000);   // level 0 = stored, not MSZIP
        QVERIFY(cabextract->test({ cr.archivePath, QStringLiteral("cab") }, QString(), ctx).ok());
        QByteArray bytes = slurp(cr.archivePath);
        QFile cut(d.filePath(QStringLiteral("cut.cab")));
        QVERIFY(cut.open(QIODevice::WriteOnly)); cut.write(bytes.left(100)); cut.close();
        QVERIFY(!cabextract->test({ cut.fileName(), QStringLiteral("cab") }, QString(), ctx).ok());
        QCOMPARE(cabextract->list({ cut.fileName(), QString() }, QString(), ctx, l).status, Status::Unsupported);
    }

    void gcabSystemCabinet()
    {
        // real-world .cab files (Microsoft redistributables) when present on this machine
        if (!have(cabextract)) QSKIP("cabextract not installed");
        const QString cab = QDir::home().filePath(QStringLiteral(".local/share/Steam/steamapps/common/Steamworks Shared/_CommonRedist/DirectX/Jun2010/Aug2009_XAudio_x86.cab"));
        if (!QFileInfo::exists(cab)) QSKIP("no system .cab sample found");
        OperationContext ctx;
        ArchiveListing l;
        QVERIFY(cabextract->list({ cab, QStringLiteral("cab") }, QString(), ctx, l).ok());
        QVERIFY(!l.entries.isEmpty());
        QVERIFY(cabextract->test({ cab, QStringLiteral("cab") }, QString(), ctx).ok());
        QTemporaryDir out;
        ExtractRequest ex;
        ex.archive = { cab, QStringLiteral("cab") };
        ex.destination = out.path();
        ex.entries = { l.entries.first().path };
        QVERIFY(cabextract->extract(ex, ctx).ok());
        QVERIFY(QFileInfo(out.filePath(l.entries.first().path)).isFile());
    }

    void unaceLive()
    {
        if (!have(unace)) QSKIP("unace not installed");
        QTemporaryDir d;
        QFile f(d.filePath(QStringLiteral("fake.ace")));
        QVERIFY(f.open(QIODevice::WriteOnly)); f.write("definitely not an ACE archive"); f.close();
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(unace->list({ f.fileName(), QStringLiteral("ace") }, QString(), ctx, l).status, Status::Unsupported);
        QCOMPARE(unace->list({ d.filePath(QStringLiteral("none.ace")), QString() }, QString(), ctx, l).status, Status::NotFound);
        // AGENT-NOTE: no ACE archive exists on this machine and none can be created.
        QSKIP("no .ace sample available: live ACE listing/extraction/password paths untested");
    }
};

void TestEngineLegacy::roundTrip(Engine *creator, Engine *reader, const QString &fmt, const QString &ext)
{
    QTemporaryDir d;
    test::TreeOptions to; to.largeFile = true;
    const QString tree = d.filePath(QStringLiteral("t"));
    test::makeSampleTree(tree, to);
    CreateRequest cr;
    cr.formatId = fmt;
    cr.archivePath = d.filePath(QStringLiteral("rt.") + ext);
    cr.items = topLevelItems(tree);
    OperationContext cctx;
    const Result cres = creator->create(cr, cctx);
    QVERIFY2(cres.ok(), qPrintable(cres.message + cres.details));
    QVERIFY(QFileInfo(cr.archivePath).isFile());
    QVERIFY(cctx.fraction() > 0.99);
    QVERIFY2(QDir(d.path()).entryList({ QStringLiteral(".qa-*") }, QDir::Files | QDir::Hidden).isEmpty(), "temp file left");

    OperationContext ctx;
    ArchiveListing l;
    const ArchiveRef ref { cr.archivePath, fmt };
    const Result lr = reader->list(ref, QString(), ctx, l);
    QVERIFY2(lr.ok(), qPrintable(lr.message + lr.details));
    const QSet<QString> paths = test::listingPaths(l);
    for (const QString &must : { QStringLiteral("hello.txt"), QStringLiteral("with space.txt"),
                                 QString::fromUtf8("ünïcødé ✓.txt"), QStringLiteral("big.bin") })
        QVERIFY2(paths.contains(must), qPrintable(must));
    for (const ArchiveEntry &e : l.entries)
        if (e.path == QLatin1String("big.bin")) QCOMPARE(e.size, qint64(3 * 1024 * 1024));

    QTemporaryDir out;
    ExtractRequest ex;
    ex.archive = ref;
    ex.destination = out.path();
    const Result er = reader->extract(ex, ctx);
    QVERIFY2(er.ok(), qPrintable(er.message + er.details));
    test::CompareOptions cmp = m_cmp;
    cmp.execBit = fmt != QLatin1String("cab");   // cabinets have no Unix mode bits
    const QString diff = test::compareTrees(tree, out.path(), cmp);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));

    // selected entries (a folder together with its descendants, plus one file)
    QTemporaryDir out2;
    ExtractRequest sel = ex;
    sel.destination = out2.path();
    sel.entries = { QStringLiteral("with space.txt") };
    for (const QString &p : paths)
        if (p == QLatin1String("docs") || p.startsWith(QStringLiteral("docs/"))) sel.entries << p;
    OperationContext sctx;
    const Result sr = reader->extract(sel, sctx);
    QVERIFY2(sr.ok(), qPrintable(sr.message + sr.details));
    QVERIFY(QFileInfo(out2.filePath(QStringLiteral("with space.txt"))).isFile());
    QVERIFY(QFileInfo(out2.filePath(QStringLiteral("docs/nested/deep/data.bin"))).isFile());
    QVERIFY(!QFileInfo::exists(out2.filePath(QStringLiteral("hello.txt"))));
    QVERIFY(!QFileInfo::exists(out2.filePath(QStringLiteral("big.bin"))));
    QVERIFY(QFileInfo(out2.filePath(QStringLiteral("docs"))).isDir());
}

QTEST_GUILESS_MAIN(TestEngineLegacy)
#include "tst_engine_legacy.moc"
