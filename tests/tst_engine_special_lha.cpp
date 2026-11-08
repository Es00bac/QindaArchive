// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/special_parsers.h"
#include "tst_engine_special_common.h"

using namespace qa;
using namespace qa::test;

class TestLha : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_engine = special::createLhaEngine();
    bool have() const { return m_engine->probe().available; }
    sp::Suite suite() const
    {
        sp::Suite s;
        s.engine = m_engine.get();
        s.formatId = QStringLiteral("lha");
        s.ext = QStringLiteral("lzh");
        s.cmp.times = true;
        return s;
    }
private slots:
    void probeAndCapabilities()
    {
        const EngineStatus st = m_engine->probe();
        if (!st.available) {
            QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/lha")));
            QSKIP("lha not installed");
        }
        QVERIFY(!st.version.isEmpty());
        const Capabilities c = m_engine->capabilities(QStringLiteral("lha"));
        QVERIFY(c.testFlag(Capability::Create) && c.testFlag(Capability::Delete) && c.testFlag(Capability::Add));
        QVERIFY(!c.testFlag(Capability::ReadPassword) && !c.testFlag(Capability::Rename) && !c.testFlag(Capability::Encrypt));
        QCOMPARE(m_engine->capabilities(QStringLiteral("zip")), Capabilities(Capability::None));
    }

    void parser()
    {
        const QString text = QString::fromUtf8(
            "drwxr-xr-x  1000/1000        0       0 ****** -lhd- 0000 Nov  8 11:13 empty-dir/\n"
            "-rw-r--r--  1000/1000        6       6 100.0% -lh0- 5a34 Nov  8 11:13 hello.txt\n"
            "lrwxrwxrwx  1000/1000        0       0 ****** -lhd- 0000 Nov  8 11:13 link -> hello.txt\n"
            "-rwxr-xr-x     0/0        40     100  40.0% -lh5- beef Mar  4  2019 dir/with space \xc3\xbc.sh\n"
            "[generic]                     50      20  40.0% -lh1- 00ff Jan  1  2001 DOS.TXT\n");
        const QList<ArchiveEntry> e = special::parseLhaListing(text);
        QCOMPARE(e.size(), 5);
        QVERIFY(e[0].isDir);
        QCOMPARE(e[1].size, 6);
        QCOMPARE(e[1].crc, QStringLiteral("5a34"));
        QVERIFY(e[2].isSymlink);
        QCOMPARE(e[2].path, QStringLiteral("link"));
        QCOMPARE(e[2].linkTarget, QStringLiteral("hello.txt"));
        QCOMPARE(e[3].path, QString::fromUtf8("dir/with space \xc3\xbc.sh"));
        QCOMPARE(e[3].method, QStringLiteral("lh5"));
        QCOMPARE(e[3].packedSize, 40);
        QCOMPARE(e[3].mode & 0777, 0755u);
        QCOMPARE(e[3].modified.date(), QDate(2019, 3, 4));
        QCOMPARE(e[4].path, QStringLiteral("DOS.TXT"));
        QCOMPARE(e[4].modified.date(), QDate(2001, 1, 1));
    }

    void roundTrip_data()
    {
        QTest::addColumn<QString>("method");
        QTest::addColumn<int>("level");
        QTest::newRow("default") << QString() << -1;
        QTest::newRow("lh5") << QStringLiteral("lh5") << -1;
        QTest::newRow("lh6") << QStringLiteral("lh6") << -1;
        QTest::newRow("lh7") << QStringLiteral("lh7") << -1;
        QTest::newRow("store") << QString() << 0;
    }
    void roundTrip()
    {
        if (!have()) QSKIP("lha not installed");
        QFETCH(QString, method);
        QFETCH(int, level);
        QTemporaryDir tmp;
        sp::Suite s = suite();
        s.options.method = method;
        s.options.level = level;
        QString archive;
        const QString err = sp::suiteRoundTrip(s, tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, { archive, QStringLiteral("lha") }, l).ok());
        const ArchiveEntry *e = sp::findEntry(l, QStringLiteral("docs/nested/notes.txt"));
        QVERIFY(e);
        if (!method.isEmpty())
            QCOMPARE(e->method, method);
        if (level == 0)
            QCOMPARE(e->method, QStringLiteral("lh0"));
        else if (method.isEmpty())
            QVERIFY(e->packedSize < e->size);  // 10000 x 'x' compresses
        QCOMPARE(l.info.engineId, QStringLiteral("lha"));
        QVERIFY(l.info.physicalSize > 0);
    }

    void prefixedCreate()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        const QString err = sp::suitePrefixCreate(suite(), tmp.path());
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void updateOperations()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteUpdate(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        UpdateRequest u;
        u.archive = { archive, QStringLiteral("lha") };
        u.renames = { { QStringLiteral("hello.txt"), QStringLiteral("hi.txt") } };
        OperationContext ctx;
        QCOMPARE(m_engine->update(u, ctx).status, Status::Unsupported);
    }

    void passwordIsRefused()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        sp::writeFile(tmp.path() + QStringLiteral("/s/a.txt"), "a");
        CreateRequest cr;
        cr.archivePath = tmp.path() + QStringLiteral("/x.lzh");
        cr.formatId = QStringLiteral("lha");
        cr.items = sp::topItems(tmp.path() + QStringLiteral("/s"));
        cr.options.password = QStringLiteral("pw");
        OperationContext ctx;
        QCOMPARE(m_engine->create(cr, ctx).status, Status::Unsupported);
        QVERIFY(!QFileInfo::exists(cr.archivePath));
    }

    void cancellation()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        QString archive;
        QString err = sp::suiteRoundTrip(suite(), tmp.path(), &archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        err = sp::suiteCancelled(suite(), tmp.path(), archive);
        QVERIFY2(err.isEmpty(), qPrintable(err));
    }

    void corruptAndMissing()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        QString archive;
        QVERIFY(sp::suiteRoundTrip(suite(), tmp.path(), &archive).isEmpty());
        QByteArray data = sp::readAll(archive);
        // flip bytes in the middle of the first data block
        for (int i = 0; i < 40; ++i)
            data[data.size() / 2 + i] = char(data[data.size() / 2 + i] ^ 0x5A);
        const QString bad = tmp.path() + QStringLiteral("/bad.lzh");
        sp::writeFile(bad, data);
        OperationContext ctx;
        const Result r = m_engine->test({ bad, QStringLiteral("lha") }, {}, ctx);
        QVERIFY2(r.status == Status::Corrupt, qPrintable(sp::describe(r)));
        const QString junk = tmp.path() + QStringLiteral("/junk.lzh");
        sp::writeFile(junk, QByteArray(300, 'q'));
        ArchiveListing l;
        QCOMPARE(sp::listArchive(*m_engine, { junk, QStringLiteral("lha") }, l).status, Status::Corrupt);
        QCOMPARE(sp::listArchive(*m_engine, { tmp.path() + QStringLiteral("/none.lzh"), QStringLiteral("lha") }, l).status,
                 Status::NotFound);
    }

    void shiftJisNames()
    {
        if (!have()) QSKIP("lha not installed");
        QTemporaryDir tmp;
        const QString name = QString::fromUtf8("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.txt");  // Japanese name
        sp::writeFile(tmp.path() + QStringLiteral("/s/") + name, "hi\n");
        const QString archive = tmp.path() + QStringLiteral("/j.lzh");
        QProcess p;
        p.setWorkingDirectory(tmp.path() + QStringLiteral("/s"));
        p.start(special_tool(), { QStringLiteral("ao5"), QStringLiteral("--system-kanji-code=utf8"),
                                  QStringLiteral("--archive-kanji-code=sjis"), archive, name });
        QVERIFY(p.waitForFinished(10000));
        ArchiveListing l;
        QVERIFY(sp::listArchive(*m_engine, { archive, QStringLiteral("lha") }, l).ok());
        QCOMPARE(l.entries.size(), 1);
        QCOMPARE(l.entries[0].path, name);
        QCOMPARE(l.info.extra.value(QStringLiteral("nameEncoding")).toString(), QStringLiteral("sjis"));
        const QString dest = tmp.path() + QStringLiteral("/out");
        QVERIFY(sp::extractTo(*m_engine, { archive, QStringLiteral("lha") }, dest, { name }).ok());
        QCOMPARE(sp::readAll(dest + QLatin1Char('/') + name), QByteArray("hi\n"));
    }

    void missingTool()
    {
        qputenv("QINDAARCHIVE_TOOL_LHA", "none");
        auto engine = special::createLhaEngine();
        const EngineStatus st = engine->probe();
        QVERIFY(!st.available);
        QVERIFY(st.missingHint.contains(QStringLiteral("app-arch/lha")));
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(engine->list({ QStringLiteral("/x.lzh"), QStringLiteral("lha") }, {}, ctx, l).status, Status::ToolMissing);
        QCOMPARE(engine->capabilities(QStringLiteral("lha")), Capabilities(Capability::None));
        qunsetenv("QINDAARCHIVE_TOOL_LHA");
    }

private:
    static QString special_tool() { return tool(QStringLiteral("lha")); }
};

QTEST_GUILESS_MAIN(TestLha)
#include "tst_engine_special_lha.moc"
