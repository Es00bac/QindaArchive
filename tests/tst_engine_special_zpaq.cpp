// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/special_parsers.h"
#include "tst_engine_special_common.h"

using namespace qa;
using namespace qa::test;

class TestZpaq : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine = special::createZpaqEngine();
    bool have() const { return m_engine->probe().available; }
    sp::Suite suite() const
    {
        sp::Suite s;
        s.engine = m_engine.get();
        s.formatId = QStringLiteral("zpaq");
        s.ext = QStringLiteral("zpaq");
        s.cmp.symlinks = false;  // zpaq never stores symlinks
        s.cmp.times = true;
        return s;
    }
private slots:
    void probeAndCapabilities()
    {
        const EngineStatus st = m_engine->probe();
        if (!st.available) {
            QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/zpaq")));
            QSKIP("zpaq not installed");
        }
        QCOMPARE(st.version, QStringLiteral("7.15"));
        const Capabilities c = m_engine->capabilities(QStringLiteral("zpaq"));
        QVERIFY(c.testFlag(Capability::Create) && c.testFlag(Capability::Delete) && c.testFlag(Capability::Encrypt)
                && c.testFlag(Capability::ReadPassword) && c.testFlag(Capability::Add));
        QVERIFY(!c.testFlag(Capability::Rename));
    }

    void parser()
    {
        const QString text = QString::fromUtf8(
            "zpaq v7.15 journaling archiver, compiled Nov  8 2026\n"
            "t.zpaq: 2 versions, 4 files, 5 fragments, 0.001180 MB\n\n"
            "- 2026-11-08 18:13:45            0 d0755 empty-dir/\n"
            "- 2026-11-08 18:13:45            6  0644 hello.txt\n"
            "- 2026-11-08 18:13:45            2  0755 script.sh\n"
            "- 2026-11-08 18:13:45            2  0644 \xc3\xbcn\xc3\xaf c\xc3\xb8d\xc3\xa9 \xe2\x9c\x93.txt\n"
            "- 2026-11-08 18:13:45           10       win dos.txt\n\n"
            "0.000014 MB of 0.000014 MB (8 files) shown\n");
        ArchiveInfo info;
        const QList<ArchiveEntry> e = special::parseZpaqListing(text, &info);
        QCOMPARE(e.size(), 5);
        QVERIFY(e[0].isDir);
        QCOMPARE(e[0].path, QStringLiteral("empty-dir"));
        QCOMPARE(e[1].size, 6);
        QCOMPARE(e[1].mode, 0100644u);
        QCOMPARE(e[2].mode, 0100755u);
        QCOMPARE(e[1].modified, QDateTime(QDate(2026, 11, 8), QTime(18, 13, 45), QTimeZone::UTC));
        QCOMPARE(e[3].path, QString::fromUtf8("\xc3\xbcn\xc3\xaf c\xc3\xb8d\xc3\xa9 \xe2\x9c\x93.txt"));
        QCOMPARE(info.extra.value(QStringLiteral("versions")).toInt(), 2);
    }

    void roundTrip_data()
    {
        QTest::addColumn<QString>("method");
        QTest::addColumn<int>("level");
        QTest::newRow("default") << QString() << -1;
        QTest::newRow("m1") << QStringLiteral("1") << -1;
        QTest::newRow("m3") << QStringLiteral("3") << -1;
        QTest::newRow("m5") << QStringLiteral("5") << -1;
        QTest::newRow("level0") << QString() << 0;
        QTest::newRow("level9") << QString() << 9;
    }
    void roundTrip()
    {
        if (!have()) QSKIP("zpaq not installed");
        QFETCH(QString, method);
        QFETCH(int, level);
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.method = method;
        s.options.level = level;
        s.options.threads = 2;
        const QString err = sp::suiteRoundTrip(s, tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void symlinksAreSkippedWithWarning()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        const QString src = tmp.path() + QStringLiteral("/src");
        makeSampleTree(src);
        CreateRequest cr;
        cr.archivePath = tmp.path() + QStringLiteral("/w.zpaq");
        cr.formatId = QStringLiteral("zpaq");
        cr.items = sp::topItems(src);
        OperationContext ctx;
        const Result r = m_engine->create(cr, ctx);
        QVERIFY2(r.ok(), qPrintable(sp::describe(r)));
        QVERIFY(r.warnings.join(QLatin1Char(' ')).contains(QStringLiteral("symbolic link")));
    }

    void prefixedCreate()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        const QString err = sp::suitePrefixCreate(suite(), tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void updateIsJournaled()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        const qint64 before = QFileInfo(archive).size();
        ArchiveListing l0;
        QVERIFY(sp::listArchive(*m_engine, { archive, QStringLiteral("zpaq") }, l0).ok());
        err = sp::suiteUpdate(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY2(QFileInfo(archive).size() > before, "journal must only grow");
        ArchiveListing l1;
        QVERIFY(sp::listArchive(*m_engine, { archive, QStringLiteral("zpaq") }, l1).ok());
        QVERIFY(l1.info.extra.value(QStringLiteral("versions")).toInt() > l0.info.extra.value(QStringLiteral("versions")).toInt());
        UpdateRequest u;
        u.archive = { archive, QStringLiteral("zpaq") };
        u.renames = { { QStringLiteral("hello.txt"), QStringLiteral("hi.txt") } };
        OperationContext ctx;
        QCOMPARE(m_engine->update(u, ctx).status, Status::Unsupported);
    }

    void passwords()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.password = QStringLiteral("s3cret pass");
        QString archive;
        QString err = sp::suiteRoundTrip(s, tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        const ArchiveRef ref { archive, QStringLiteral("zpaq") };
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, ref, l, s.password).ok());
        QVERIFY(l.info.encryptedHeaders && l.info.encryptedEntries);
        // names are encrypted too: listing needs the password
        QCOMPARE(sp::listArchive(*m_engine, ref, l).status, Status::PasswordRequired);
        QCOMPARE(sp::listArchive(*m_engine, ref, l, QStringLiteral("nope")).status, Status::WrongPassword);
        QCOMPARE(sp::extractTo(*m_engine, ref, tmp.path() + QStringLiteral("/nopw")).status, Status::PasswordRequired);
        QCOMPARE(sp::extractTo(*m_engine, ref, tmp.path() + QStringLiteral("/wrong"), {}, QStringLiteral("nope")).status,
                 Status::WrongPassword);
        OperationContext ctx;
        QCOMPARE(m_engine->test(ref, {}, ctx).status, Status::PasswordRequired);
        QCOMPARE(m_engine->test(ref, QStringLiteral("nope"), ctx).status, Status::WrongPassword);
        err = sp::suiteUpdate(s, tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        // the bytes on disk must not contain the plain text of the data
        QVERIFY(!sp::readAll(archive).contains("Hello, archive!"));
    }

    void cancellation()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteCancelled(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        // cancel while a slow create is running
        TreeOptions big;
        big.largeFile = true;
        const QString src = tmp.path() + QStringLiteral("/big");
        makeSampleTree(src, big);
        const QString target = tmp.path() + QStringLiteral("/slow.zpaq");
        CreateRequest cr;
        cr.archivePath = target;
        cr.formatId = QStringLiteral("zpaq");
        cr.items = sp::topItems(src);
        cr.options.method = QStringLiteral("5");
        cr.options.threads = 1;
        const Result r = sp::runCancelledLater(150, [&](OperationContext &ctx) { return m_engine->create(cr, ctx); });
        QCOMPARE(r.status, Status::Cancelled);
        QVERIFY(!QFileInfo::exists(target));
        for (const QString &n : QDir(tmp.path()).entryList(QDir::Files | QDir::Hidden))
            QVERIFY2(!n.contains(QStringLiteral(".qa-")), qPrintable(n));
    }

    void corruptAndMissing()
    {
        if (!have()) QSKIP("zpaq not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        QString archive;
        QVERIFY(sp::suiteRoundTrip(s, tmp.path(), &archive).isEmpty());
        QByteArray data = sp::readAll(archive);
        for (int i = 0; i < 16; ++i)
            data[60 + i] = char(data[60 + i] ^ 0x5A);
        const QString bad = tmp.path() + QStringLiteral("/bad.zpaq");
        sp::writeFile(bad, data);
        OperationContext ctx;
        const Result r = m_engine->test({ bad, QStringLiteral("zpaq") }, {}, ctx);
        QVERIFY2(r.status == Status::Corrupt, qPrintable(sp::describe(r)));
        ArchiveListing l;
        QCOMPARE(sp::listArchive(*m_engine, { tmp.path() + QStringLiteral("/none.zpaq"), QStringLiteral("zpaq") }, l).status,
                 Status::NotFound);
    }

    void missingTool()
    {
        qputenv("QINDAARCHIVE_TOOL_ZPAQ", "none");
        auto engine = special::createZpaqEngine();
        const EngineStatus st = engine->probe();
        QVERIFY(!st.available);
        QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/zpaq")));
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(engine->list({ QStringLiteral("/x.zpaq"), QStringLiteral("zpaq") }, {}, ctx, l).status, Status::ToolMissing);
        qunsetenv("QINDAARCHIVE_TOOL_ZPAQ");
    }
};

QTEST_GUILESS_MAIN(TestZpaq)
#include "tst_engine_special_zpaq.moc"
