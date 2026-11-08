// SPDX-License-Identifier: LGPL-3.0-or-later
// RAR engine tests. No `rar` creator and no sample .rar exist on this machine, so
// fixtures are hand-assembled stored (-m0) RAR5 archives built from the published
// RAR 5.0 format description (CRC32 headers, vint fields, stored data).
#include "engines/engine_factories.h"
#include "engines/rar_internal.h"
#include "test_support.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace qa;

namespace {

quint32 crc32(const QByteArray &d)
{
    static quint32 table[256];
    static bool init = false;
    if (!init) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    quint32 c = 0xFFFFFFFFu;
    for (uchar b : d) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return ~c;
}

QByteArray vint(quint64 n)
{
    QByteArray o;
    do {
        uchar b = n & 0x7F;
        n >>= 7;
        o.append(char(n ? (b | 0x80) : b));
    } while (n);
    return o;
}

QByteArray le32(quint32 v)
{
    QByteArray o;
    for (int i = 0; i < 4; ++i) o.append(char((v >> (8 * i)) & 0xFF));
    return o;
}

QByteArray header(const QByteArray &body)
{
    const QByteArray d = vint(body.size()) + body;
    return le32(crc32(d)) + d;
}

QByteArray fileBlock(const QString &name, const QByteArray &data, bool isDir, quint32 mode)
{
    const QByteArray n = name.toUtf8();
    QByteArray b = vint(2) + vint(isDir ? 0 : 2);               // type file, header flags (data area)
    if (!isDir) b += vint(data.size());
    b += vint(isDir ? 0x1 | 0x2 : 0x2 | 0x4);                    // file flags: dir, mtime, crc32
    b += vint(isDir ? 0 : data.size()) + vint(mode) + le32(1700000000);
    if (!isDir) b += le32(crc32(data));
    b += vint(0) + vint(1) + vint(n.size()) + n;                 // method m0, host Unix
    return header(b) + (isDir ? QByteArray() : data);
}

struct F { QString name; QByteArray data; bool dir = false; };

QByteArray buildRar5(const QList<F> &files)
{
    QByteArray out("Rar!\x1A\x07\x01\x00", 8);
    out += header(vint(1) + vint(0) + vint(0));
    for (const F &f : files)
        out += fileBlock(f.name, f.data, f.dir, f.dir ? 040755 : 0100644);
    out += header(vint(5) + vint(0) + vint(0));
    return out;
}

QList<F> sampleFiles()
{
    return { { "docs", {}, true },
             { "docs/with space.txt", "spaces in names\n" },
             { QString::fromUtf8("docs/ünïcødé ✓.txt"), "unicode name\n" },
             { "bin.dat", QByteArray(5000, '\x7f') + QByteArray::fromHex("00ff10") },
             { "star*.txt", "star\n" },
             { "starx.txt", "other\n" } };
}

const char *kCaptured =
    "UNRAR 7.30 beta 1 freeware      Copyright (c) 1993-2026 Alexander Roshal\n\n"
    "Archive: t.rar\nDetails: RAR 5, solid, volume, recovery record\n\n"
    "        Name: d\n        Type: Directory\n       mtime: 2023-11-14 15:13:20,000000000\n"
    "  Attributes: drwxr-xr-x\n     Host OS: Unix\n Compression: RAR 5.0(v50) -m0\n\n"
    "        Name: d/a b.txt\n        Type: File\n        Size: 10\n Packed size: 7\n       Ratio: 70%\n"
    "       mtime: 2023-11-14 15:13:20,000000000\n  Attributes: -rwxr-xr-x\n       CRC32: B180D29D\n"
    "     Host OS: Unix\n Compression: RAR 5.0(v50) -m3 -md=128k\n       Flags: encrypted\n\n"
    "        Name: lnk\n        Type: Unix symbolic link\n        Size: 1\n  Attributes: lrwxrwxrwx\n"
    "      Target: d/a b.txt\n\n"
    "     Service: RR\n\n     Service: EOF\n";

} // namespace

class TestEngineRar : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine;
    QTemporaryDir m_dir;
    QString m_rar;

    QString write(const QString &name, const QByteArray &data)
    {
        const QString p = m_dir.filePath(name);
        QFile f(p);
        [&] { QVERIFY(f.open(QIODevice::WriteOnly)); }();
        f.write(data);
        return p;
    }
    bool haveUnrar() const { return !test::tool(QStringLiteral("unrar")).isEmpty(); }

private slots:
    void initTestCase()
    {
        m_engine = createRarEngine();
        m_rar = write("sample.rar", buildRar5(sampleFiles()));
    }

    void parserCapturedOutput()
    {
        const rar::ParsedListing p = rar::parseTechnicalListing(QString::fromUtf8(kCaptured));
        QCOMPARE(p.entries.size(), 3);
        QVERIFY(p.entries[0].isDir);
        QCOMPARE(p.entries[0].mode & 07777u, 0755u);
        QCOMPARE(p.entries[1].path, QStringLiteral("d/a b.txt"));
        QCOMPARE(p.entries[1].size, qint64(10));
        QCOMPARE(p.entries[1].packedSize, qint64(7));
        QCOMPARE(p.entries[1].crc, QStringLiteral("B180D29D"));
        QVERIFY(p.entries[1].encrypted);
        QVERIFY(p.entries[1].method.contains(QStringLiteral("-m3")));
        QVERIFY(p.entries[1].modified.isValid());
        QVERIFY(p.entries[2].isSymlink);
        QCOMPARE(p.entries[2].linkTarget, QStringLiteral("d/a b.txt"));
        QVERIFY(p.info.solid);
        QVERIFY(p.info.multiVolume);
        QVERIFY(p.info.hasRecoveryRecord);
        QVERIFY(p.info.encryptedEntries);
        QCOMPARE(p.info.formatName, QStringLiteral("RAR 5"));
    }

    void errorMapping_data()
    {
        QTest::addColumn<int>("code");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("pw");
        QTest::addColumn<int>("status");
        auto S = [](Status s) { return int(s); };
        QTest::newRow("ok") << 0 << "" << false << S(Status::Ok);
        QTest::newRow("warning") << 1 << "" << false << S(Status::Ok);
        QTest::newRow("wrong") << 11 << "The specified password is incorrect." << true << S(Status::WrongPassword);
        QTest::newRow("wrong rar4") << 3 << "Checksum error in the encrypted file x. Corrupt file or wrong password." << true << S(Status::WrongPassword);
        QTest::newRow("required") << 11 << "Incorrect password" << false << S(Status::PasswordRequired);
        QTest::newRow("enter") << 2 << "Enter password (will not be echoed)" << false << S(Status::PasswordRequired);
        QTest::newRow("crc") << 3 << "CRC failed in a.txt. The file is corrupt" << false << S(Status::Corrupt);
        QTest::newRow("notrar") << 2 << "x.exe is not RAR archive" << false << S(Status::Unsupported);
        QTest::newRow("open") << 6 << "Cannot open x.rar" << false << S(Status::NotFound);
        QTest::newRow("nomatch") << 10 << "No files to extract" << false << S(Status::NotFound);
        QTest::newRow("write") << 5 << "Write error" << false << S(Status::Failed);
    }
    void errorMapping()
    {
        QFETCH(int, code); QFETCH(QString, text); QFETCH(bool, pw); QFETCH(int, status);
        QCOMPARE(int(rar::mapExit(code, text, pw, QString()).status), status);
    }

    void helpers()
    {
        QCOMPARE(rar::percentOf(QStringLiteral("Extracting  o/x.bin     37%  OK ")), 37);
        QCOMPARE(rar::percentOf(QStringLiteral("All OK")), -1);
        QCOMPARE(rar::rarMethodForLevel(0), 0);
        QCOMPARE(rar::rarMethodForLevel(9), 5);
        QCOMPARE(rar::rarMethodForLevel(5), 3);
        QTemporaryDir d;
        for (const char *n : { "m.part1.rar", "m.part2.rar", "m.part3.rar", "other.part1.rar" })
            QFile(d.filePath(QString::fromLatin1(n))).open(QIODevice::WriteOnly);
        QCOMPARE(rar::volumeSet(d.filePath(QStringLiteral("m.part1.rar"))).size(), 3);
        for (const char *n : { "o.rar", "o.r00", "o.r01" })
            QFile(d.filePath(QString::fromLatin1(n))).open(QIODevice::WriteOnly);
        QCOMPARE(rar::volumeSet(d.filePath(QStringLiteral("o.rar"))).size(), 3);
    }

    void capabilities()
    {
        QCOMPARE(m_engine->id(), QStringLiteral("rar"));
        const EngineStatus st = m_engine->probe();
        QCOMPARE(st.available, haveUnrar());
        if (!st.available)
            QVERIFY(st.missingHint.contains(QStringLiteral("unrar")));
        QCOMPARE(m_engine->capabilities(QStringLiteral("zip")), Capabilities(Capability::None));
        if (!haveUnrar()) QSKIP("unrar not installed");
        const Capabilities rar = m_engine->capabilities(QStringLiteral("rar"));
        QVERIFY(rar.testFlag(Capability::List) && rar.testFlag(Capability::Extract) && rar.testFlag(Capability::Test));
        QVERIFY(m_engine->capabilities(QStringLiteral("exe")).testFlag(Capability::List));
        // without the proprietary creator nothing may advertise writing
        const bool haveRar = !test::tool(QStringLiteral("rar")).isEmpty();
        QCOMPARE(rar.testFlag(Capability::Create), haveRar);
        QVERIFY(!m_engine->capabilities(QStringLiteral("exe")).testFlag(Capability::Create));
    }

    void listSample()
    {
        if (!haveUnrar()) QSKIP("unrar not installed");
        OperationContext ctx;
        ArchiveListing l;
        const Result r = m_engine->list({ m_rar, QStringLiteral("rar") }, QString(), ctx, l);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        const QSet<QString> want { "docs", "docs/with space.txt", QString::fromUtf8("docs/ünïcødé ✓.txt"), "bin.dat",
                                   "star*.txt", "starx.txt" };
        QCOMPARE(test::listingPaths(l), want);
        for (const ArchiveEntry &e : l.entries) {
            if (e.path == QLatin1String("docs")) QVERIFY(e.isDir);
            if (e.path == QLatin1String("bin.dat")) {
                QCOMPARE(e.size, qint64(5003));
                QVERIFY(!e.crc.isEmpty());
                QVERIFY(!e.encrypted);
            }
        }
        QCOMPARE(l.info.engineId, QStringLiteral("rar"));
        QVERIFY(!l.info.solid && !l.info.multiVolume);
        QCOMPARE(l.info.physicalSize, QFileInfo(m_rar).size());
    }

    void extractAllAndSelected()
    {
        if (!haveUnrar()) QSKIP("unrar not installed");
        QTemporaryDir out;
        OperationContext ctx;
        ExtractRequest req;
        req.archive = { m_rar, QStringLiteral("rar") };
        req.destination = out.path();
        Result r = m_engine->extract(req, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QFile f(out.filePath(QStringLiteral("bin.dat")));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), sampleFiles()[3].data);
        QVERIFY(QFileInfo(out.filePath(QString::fromUtf8("docs/ünïcødé ✓.txt"))).isFile());
        QVERIFY(QFileInfo(out.filePath(QStringLiteral("docs/with space.txt"))).isFile());
        QVERIFY(ctx.fraction() > 0.99);

        // selection, including a name with a wildcard character (unrar expands it in @listfile)
        QTemporaryDir out2;
        OperationContext ctx2;
        req.destination = out2.path();
        req.entries = { QStringLiteral("star*.txt"), QStringLiteral("docs"), QStringLiteral("docs/with space.txt") };
        r = m_engine->extract(req, ctx2);
        QVERIFY2(r.ok(), qPrintable(r.message + r.details));
        QVERIFY(QFileInfo(out2.filePath(QStringLiteral("star*.txt"))).isFile());
        QVERIFY(!QFileInfo::exists(out2.filePath(QStringLiteral("starx.txt"))));
        QVERIFY(!QFileInfo::exists(out2.filePath(QStringLiteral("bin.dat"))));
        QVERIFY(QFileInfo(out2.filePath(QStringLiteral("docs/with space.txt"))).isFile());
        QVERIFY(!QFileInfo::exists(out2.filePath(QString::fromUtf8("docs/ünïcødé ✓.txt"))));
        QVERIFY(!r.warnings.isEmpty());

        req.entries = { QStringLiteral("missing.txt") };
        QCOMPARE(m_engine->extract(req, ctx2).status, Status::NotFound);
    }

    void testCommandAndCorruption()
    {
        if (!haveUnrar()) QSKIP("unrar not installed");
        OperationContext ctx;
        QVERIFY(m_engine->test({ m_rar, QStringLiteral("rar") }, QString(), ctx).ok());
        QByteArray bytes = buildRar5(sampleFiles());
        const qsizetype at = bytes.indexOf(QByteArray(100, '\x7f')) + 50;
        bytes[at] = '\x01';   // data byte of bin.dat: CRC32 no longer matches
        const QString bad = write("bad.rar", bytes);
        const Result r = m_engine->test({ bad, QStringLiteral("rar") }, QString(), ctx);
        QCOMPARE(r.status, Status::Corrupt);
        QVERIFY(!r.details.isEmpty());
        QTemporaryDir out;
        ExtractRequest req;
        req.archive = { bad, QStringLiteral("rar") };
        req.destination = out.path();
        QCOMPARE(m_engine->extract(req, ctx).status, Status::Corrupt);
    }

    void notARarAndMissing()
    {
        if (!haveUnrar()) QSKIP("unrar not installed");
        OperationContext ctx;
        ArchiveListing l;
        const QString junk = write("junk.exe", QByteArray("MZ not an sfx at all"));
        QCOMPARE(m_engine->list({ junk, QStringLiteral("exe") }, QString(), ctx, l).status, Status::Unsupported);
        QCOMPARE(m_engine->list({ m_dir.filePath(QStringLiteral("nope.rar")), QString() }, QString(), ctx, l).status,
                 Status::NotFound);
    }

    void cancellation()
    {
        if (!haveUnrar()) QSKIP("unrar not installed");
        OperationContext ctx;
        ctx.cancel();
        ArchiveListing l;
        QCOMPARE(m_engine->list({ m_rar, QStringLiteral("rar") }, QString(), ctx, l).status, Status::Cancelled);
        QTemporaryDir out;
        ExtractRequest req;
        req.archive = { m_rar, QStringLiteral("rar") };
        req.destination = out.path();
        QCOMPARE(m_engine->extract(req, ctx).status, Status::Cancelled);
    }

    // ---- tests that need the proprietary `rar` (QINDAARCHIVE_TOOL_RAR=/path/to/rar or on PATH) ----
    void createWithoutRarIsToolMissing()
    {
        if (!test::tool(QStringLiteral("rar")).isEmpty()) QSKIP("rar is available; see the create tests");
        CreateRequest req;
        req.formatId = QStringLiteral("rar");
        req.archivePath = m_dir.filePath(QStringLiteral("new.rar"));
        req.items = { { m_rar, QStringLiteral("sample.rar") } };
        OperationContext ctx;
        QCOMPARE(m_engine->create(req, ctx).status, Status::ToolMissing);
        QVERIFY(!QFileInfo::exists(req.archivePath));
        QSKIP("proprietary `rar` is not installed: create/update/volumes/encryption tests skipped");
    }

};

QTEST_GUILESS_MAIN(TestEngineRar)
#include "tst_engine_rar.moc"
