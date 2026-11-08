// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/special_parsers.h"
#include "tst_engine_special_common.h"

using namespace qa;
using namespace qa::test;

class TestArj : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine = special::createArjEngine();
    bool have() const { return m_engine->probe().available; }
    sp::Suite suite() const
    {
        sp::Suite s;
        s.engine = m_engine.get();
        s.formatId = QStringLiteral("arj");
        s.ext = QStringLiteral("arj");
        s.cmp.times = true;
        return s;
    }
private slots:
    void probeAndCapabilities()
    {
        const EngineStatus st = m_engine->probe();
        if (!st.available) {
            QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/arj")));
            QSKIP("arj not installed");
        }
        QCOMPARE(st.version, QStringLiteral("3.10"));
        const Capabilities c = m_engine->capabilities(QStringLiteral("arj"));
        QVERIFY(c.testFlag(Capability::Create) && c.testFlag(Capability::Delete) && c.testFlag(Capability::ReadPassword)
                && c.testFlag(Capability::Encrypt));
        QVERIFY(!c.testFlag(Capability::Rename) && !c.testFlag(Capability::EncryptHeaders));
        QCOMPARE(m_engine->capabilities(QStringLiteral("lha")), Capabilities(Capability::None));
    }

    void parser()
    {
        const QString text = QString::fromUtf8(
            "Archive created: 2026-11-08 11:14:16, modified: 2026-11-08 11:14:16\n"
            "Sequence/Pathname/Comment/Chapters\n"
            "Rev/Host OS    Original Compressed Ratio DateTime modified Attributes/GUA BPMGS\n"
            "------------ ---------- ---------- ----- ----------------- -------------- -----\n"
            "001) hello.txt\n"
            " 11 UNIX              6         15 2.500 26-11-08 11:13:45 -rw-r--r-- ---   11 \n"
            "                                   DTA   26-11-08 11:13:45\n"
            "002) link\n"
            " 11 UNIX              0          0 0.000 26-11-08 11:13:45 urw-r--r-- ---   01 \n"
            "    SymLink -> hello.txt\n"
            "003) sub/deep\n"
            " 11 UNIX              0          0 0.000 26-11-08 11:13:45 drwxr-xr-x ---  +01 \n"
            "004) \xc3\xbcn\xc3\xaf c\xc3\xb8d\xc3\xa9 \xe2\x9c\x93.txt\n"
            " 11 UNIX              2          2 1.000 26-11-08 11:13:45 -rw-r--r-- ---   0  \n"
            "005) DOS\\OLD.TXT\n"
            "  2 MS-DOS           10          5 0.500 92-03-04 10:11:12 --A ---   1  \n"
            "------------ ---------- ---------- -----\n");
        ArchiveInfo info;
        const QList<ArchiveEntry> e = special::parseArjListing(text, &info);
        QCOMPARE(e.size(), 5);
        QCOMPARE(e[0].path, QStringLiteral("hello.txt"));
        QCOMPARE(e[0].size, 6);
        QCOMPARE(e[0].packedSize, 15);
        QVERIFY(e[0].encrypted);
        QVERIFY(info.encryptedEntries);
        QCOMPARE(e[0].mode, 0100644u);
        QCOMPARE(e[0].modified, QDateTime(QDate(2026, 11, 8), QTime(11, 13, 45)));
        QVERIFY(e[1].isSymlink);
        QCOMPARE(e[1].linkTarget, QStringLiteral("hello.txt"));
        QVERIFY(e[2].isDir);
        QCOMPARE(e[3].path, QString::fromUtf8("\xc3\xbcn\xc3\xaf c\xc3\xb8d\xc3\xa9 \xe2\x9c\x93.txt"));
        QVERIFY(!e[3].encrypted);
        QCOMPARE(e[4].path, QStringLiteral("DOS/OLD.TXT"));
        QCOMPARE(e[4].attributes, QStringLiteral("--A"));
        QCOMPARE(e[4].modified.date(), QDate(1992, 3, 4));
        QCOMPARE(info.formatName, QStringLiteral("ARJ"));
    }

    void roundTrip_data()
    {
        QTest::addColumn<int>("level");
        QTest::newRow("default") << -1;
        QTest::newRow("store") << 0;
        QTest::newRow("fast") << 2;
        QTest::newRow("max") << 9;
    }
    void roundTrip()
    {
        if (!have()) QSKIP("arj not installed");
        QFETCH(int, level);
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.level = level;
        const QString err = sp::suiteRoundTrip(s, tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void prefixedCreate()
    {
        if (!have()) QSKIP("arj not installed");
        QTemporaryDir tmp;
        const QString err = sp::suitePrefixCreate(suite(), tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void updateOperations()
    {
        if (!have()) QSKIP("arj not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteUpdate(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void passwords()
    {
        if (!have()) QSKIP("arj not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.password = QStringLiteral("s3cret pass");
        QString archive;
        QString err = sp::suiteRoundTrip(s, tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));  // includes list/extract/test with the right password
        const ArchiveRef ref { archive, QStringLiteral("arj") };
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, ref, l).ok());  // names stay readable without the password
        QVERIFY(l.info.encryptedEntries);
        QVERIFY(!l.info.encryptedHeaders);
        QVERIFY(sp::findEntry(l, QStringLiteral("hello.txt"))->encrypted);
        const QString d1 = tmp.path() + QStringLiteral("/nopw");
        QCOMPARE(sp::extractTo(*m_engine, ref, d1).status, Status::PasswordRequired);
        const QString d2 = tmp.path() + QStringLiteral("/wrong");
        QCOMPARE(sp::extractTo(*m_engine, ref, d2, {}, QStringLiteral("nope")).status, Status::WrongPassword);
        OperationContext ctx;
        QCOMPARE(m_engine->test(ref, {}, ctx).status, Status::PasswordRequired);
        QCOMPARE(m_engine->test(ref, QStringLiteral("nope"), ctx).status, Status::WrongPassword);
        // update keeps the archive readable with the same password
        err = sp::suiteUpdate(s, tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void cancellation()
    {
        if (!have()) QSKIP("arj not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteCancelled(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void corruptAndMissing()
    {
        if (!have()) QSKIP("arj not installed");
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.level = 0;  // stored data: a flipped byte is a CRC error
        QString archive;
        QVERIFY(sp::suiteRoundTrip(s, tmp.path(), &archive).isEmpty());
        QByteArray data = sp::readAll(archive);
        const int pos = data.indexOf("Hello, archive!");
        QVERIFY(pos > 0);
        data[pos + 3] = 'X';
        const QString bad = tmp.path() + QStringLiteral("/bad.arj");
        sp::writeFile(bad, data);
        OperationContext ctx;
        const Result r = m_engine->test({ bad, QStringLiteral("arj") }, {}, ctx);
        QVERIFY2(r.status == Status::Corrupt, qPrintable(sp::describe(r)));
        const QString junk = tmp.path() + QStringLiteral("/junk.arj");
        sp::writeFile(junk, QByteArray(300, 'q'));
        ArchiveListing l;
        QCOMPARE(sp::listArchive(*m_engine, { junk, QStringLiteral("arj") }, l).status, Status::Corrupt);
        QCOMPARE(sp::listArchive(*m_engine, { tmp.path() + QStringLiteral("/none.arj"), QStringLiteral("arj") }, l).status,
                 Status::NotFound);
    }

    void missingTool()
    {
        qputenv("QINDAARCHIVE_TOOL_ARJ", "none");
        auto engine = special::createArjEngine();
        const EngineStatus st = engine->probe();
        QVERIFY(!st.available);
        QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/arj")));
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(engine->list({ QStringLiteral("/x.arj"), QStringLiteral("arj") }, {}, ctx, l).status, Status::ToolMissing);
        QCOMPARE(engine->capabilities(QStringLiteral("arj")), Capabilities(Capability::None));
        qunsetenv("QINDAARCHIVE_TOOL_ARJ");
    }
};

QTEST_GUILESS_MAIN(TestArj)
#include "tst_engine_special_arj.moc"
