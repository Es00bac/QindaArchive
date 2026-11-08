// SPDX-License-Identifier: LGPL-3.0-or-later
// innoextract (Inno Setup) and unshield (InstallShield) engines. No installer
// fixture can be built on this machine, so the listing parsers are covered
// with representative tool output and the live paths run only when a fixture
// is supplied through QINDAARCHIVE_TEST_INNO / QINDAARCHIVE_TEST_ISCAB
// (absolute path of a setup .exe / data1.cab) or found in a few known places.
#include "engines/engine_factories.h"
#include "engines/special_parsers.h"
#include "tst_engine_special_common.h"

using namespace qa;
using namespace qa::test;

namespace {
QString fixture(const char *env)
{
    const QString p = qEnvironmentVariable(env);
    return QFileInfo::exists(p) ? p : QString();
}
} // namespace

class TestInstallers : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> m_inno = special::createInnoextractEngine();
    std::unique_ptr<Engine> m_shield = special::createUnshieldEngine();
private slots:
    void capabilitiesAndProbe()
    {
        const EngineStatus i = m_inno->probe();
        const EngineStatus u = m_shield->probe();
        if (!i.available)
            QVERIFY(i.missingHint.contains(QStringLiteral("app-arch/innoextract")));
        if (!u.available)
            QVERIFY(u.missingHint.contains(QStringLiteral("app-arch/unshield")));
        if (i.available) {
            QVERIFY(i.version.startsWith(QStringLiteral("1.")));
            const Capabilities c = m_inno->capabilities(QStringLiteral("inno"));
            QVERIFY(c.testFlag(Capability::List) && c.testFlag(Capability::Extract) && c.testFlag(Capability::Test)
                    && c.testFlag(Capability::ReadPassword));
            QVERIFY(!c.testFlag(Capability::Create) && !c.testFlag(Capability::Delete));
            QCOMPARE(m_inno->capabilities(QStringLiteral("exe")), Capabilities(Capability::None));
        }
        if (u.available) {
            QVERIFY(!u.version.isEmpty());
            const Capabilities c = m_shield->capabilities(QStringLiteral("installshield"));
            QVERIFY(c.testFlag(Capability::List) && c.testFlag(Capability::Extract) && c.testFlag(Capability::Test));
            QVERIFY(!c.testFlag(Capability::Create) && !c.testFlag(Capability::ReadPassword));
            QCOMPARE(m_shield->capabilities(QStringLiteral("inno")), Capabilities(Capability::None));
        }
    }

    void factoryReturnsAllEngines()
    {
        const auto engines = createSpecialToolEngines();
        QStringList ids;
        for (const auto &e : engines)
            ids << e->id();
        QCOMPARE(ids, QStringList({ "lha", "arj", "zpaq", "innoextract", "unshield", "squashfs" }));
    }

    void innoParser()
    {
        const QString text = QString::fromUtf8(
            "Listing \"My App\" - setup data version 5.5.0\n"
            " - \"app/MyApp.exe\" - 1.5 MiB\n"
            " - \"app/readme.txt\" - 1234 bytes\n"
            " - \"app/data/\xc3\xbcn\xc3\xaf.dat\" [german] - 12 KiB\n"
            " - \"tmp/setup helper.exe\" (temp) - 3 B\n"
            " - \"app/secret.bin\" - 10 KiB - encrypted\n"
            "Done.\n");
        ArchiveInfo info;
        const QList<ArchiveEntry> e = special::parseInnoListing(text, &info);
        QCOMPARE(e.size(), 5);
        QCOMPARE(e[0].path, QStringLiteral("app/MyApp.exe"));
        QCOMPARE(e[0].size, qint64(1.5 * 1024 * 1024));
        QCOMPARE(e[1].size, 1234);
        QCOMPARE(e[2].path, QString::fromUtf8("app/data/\xc3\xbcn\xc3\xaf.dat"));
        QCOMPARE(e[3].path, QStringLiteral("tmp/setup helper.exe"));
        QCOMPARE(e[3].size, 3);
        QVERIFY(e[4].encrypted);
        QVERIFY(info.encryptedEntries);
        QCOMPARE(info.extra.value(QStringLiteral("setupDataVersion")).toString(), QStringLiteral("5.5.0"));
        QCOMPARE(info.extra.value(QStringLiteral("applicationName")).toString(), QStringLiteral("My App"));
        QVERIFY(info.extra.value(QStringLiteral("sizesApproximate")).toBool());
        QCOMPARE(info.formatName, QStringLiteral("Inno Setup installer"));
        // Windows separators and odd paths are normalized
        const QList<ArchiveEntry> w = special::parseInnoListing(QStringLiteral(" - \"app\\\\sub\\\\f.txt\"\n"), nullptr);
        QCOMPARE(w.size(), 1);
        QCOMPARE(w[0].path, QStringLiteral("app/sub/f.txt"));
    }

    void unshieldParser()
    {
        const QString text = QString::fromUtf8(
            "Cabinet: /x/data1.cab\n"
            " Size  Name\n"
            "--------------------\n"
            "    1234  Program_Files/App/app.exe\n"
            "      12  Program_Files/App/\xc3\xbc.dll\n"
            "     100  Support\\\\old name.txt\n"
            "--------------------\n"
            "     3 files\n");
        const QList<ArchiveEntry> e = special::parseUnshieldListing(text);
        QCOMPARE(e.size(), 3);
        QCOMPARE(e[0].path, QStringLiteral("Program_Files/App/app.exe"));
        QCOMPARE(e[0].size, 1234);
        QCOMPARE(e[1].path, QString::fromUtf8("Program_Files/App/\xc3\xbc.dll"));
        QCOMPARE(e[2].path, QStringLiteral("Support/old name.txt"));
    }

    void notAnInstaller()
    {
        QTemporaryDir tmp;
        const QString file = tmp.path() + QStringLiteral("/fake.exe");
        sp::writeFile(file, QByteArray(4096, 'M'));
        ArchiveListing l;
        if (m_inno->probe().available) {
            QCOMPARE(sp::listArchive(*m_inno, { file, QStringLiteral("inno") }, l).status, Status::Unsupported);
            QCOMPARE(sp::listArchive(*m_inno, { tmp.path() + QStringLiteral("/none.exe"), QStringLiteral("inno") }, l).status,
                     Status::NotFound);
            OperationContext ctx;
            QCOMPARE(m_inno->test({ file, QStringLiteral("inno") }, {}, ctx).status, Status::Unsupported);
        }
        if (m_shield->probe().available) {
            QCOMPARE(sp::listArchive(*m_shield, { file, QStringLiteral("installshield") }, l).status, Status::Unsupported);
            QCOMPARE(sp::listArchive(*m_shield, { tmp.path() + QStringLiteral("/none.cab"), QStringLiteral("installshield") }, l).status,
                     Status::NotFound);
        }
    }

    void liveInno()
    {
        const QString exe = fixture("QINDAARCHIVE_TEST_INNO");
        if (exe.isEmpty() || !m_inno->probe().available)
            QSKIP("no Inno Setup installer fixture (set QINDAARCHIVE_TEST_INNO) or innoextract missing");
        const ArchiveRef ref { exe, QStringLiteral("inno") };
        ArchiveListing l;
        const Result lr = sp::listArchive(*m_inno, ref, l);
        QVERIFY2(lr.ok(), qPrintable(sp::describe(lr)));
        QVERIFY(!l.entries.isEmpty());
        OperationContext ctx;
        QVERIFY2(m_inno->test(ref, {}, ctx).ok(), "test()");
        QTemporaryDir tmp;
        const QString all = tmp.path() + QStringLiteral("/all");
        QVERIFY(sp::extractTo(*m_inno, ref, all).ok());
        QVERIFY(sp::countTree(all) > 0);
        const QString one = tmp.path() + QStringLiteral("/one");
        QVERIFY(sp::extractTo(*m_inno, ref, one, { l.entries.first().path }).ok());
        QVERIFY(QFileInfo::exists(one + QLatin1Char('/') + l.entries.first().path));
        QVERIFY(sp::countTree(one) < sp::countTree(all) || l.entries.size() == 1);
    }

    void liveUnshield()
    {
        const QString cab = fixture("QINDAARCHIVE_TEST_ISCAB");
        if (cab.isEmpty() || !m_shield->probe().available)
            QSKIP("no InstallShield cabinet fixture (set QINDAARCHIVE_TEST_ISCAB) or unshield missing");
        const ArchiveRef ref { cab, QStringLiteral("installshield") };
        ArchiveListing l;
        const Result lr = sp::listArchive(*m_shield, ref, l);
        QVERIFY2(lr.ok(), qPrintable(sp::describe(lr)));
        QVERIFY(!l.entries.isEmpty());
        OperationContext ctx;
        QVERIFY2(m_shield->test(ref, {}, ctx).ok(), "test()");
        QTemporaryDir tmp;
        const QString all = tmp.path() + QStringLiteral("/all");
        QVERIFY(sp::extractTo(*m_shield, ref, all).ok());
        QVERIFY(sp::countTree(all) > 0);
        const QString one = tmp.path() + QStringLiteral("/one");
        QVERIFY(sp::extractTo(*m_shield, ref, one, { l.entries.first().path }).ok());
        QVERIFY(QFileInfo::exists(one + QLatin1Char('/') + l.entries.first().path));
    }

    void cancellation()
    {
        QTemporaryDir tmp;
        const QString file = tmp.path() + QStringLiteral("/fake.exe");
        sp::writeFile(file, QByteArray(4096, 'M'));
        OperationContext ctx;
        ctx.cancel();
        ArchiveListing l;
        if (m_inno->probe().available)
            QCOMPARE(m_inno->list({ file, QStringLiteral("inno") }, {}, ctx, l).status, Status::Cancelled);
        if (m_shield->probe().available)
            QCOMPARE(m_shield->list({ file, QStringLiteral("installshield") }, {}, ctx, l).status, Status::Cancelled);
    }

    void missingTools()
    {
        qputenv("QINDAARCHIVE_TOOL_INNOEXTRACT", "none");
        qputenv("QINDAARCHIVE_TOOL_UNSHIELD", "none");
        auto inno = special::createInnoextractEngine();
        auto shield = special::createUnshieldEngine();
        QVERIFY(!inno->probe().available && !shield->probe().available);
        QVERIFY(inno->probe().missingHint.contains(QStringLiteral("app-arch/innoextract")));
        QVERIFY(shield->probe().missingHint.contains(QStringLiteral("app-arch/unshield")));
        OperationContext ctx;
        ArchiveListing l;
        QCOMPARE(inno->list({ QStringLiteral("/x.exe"), QStringLiteral("inno") }, {}, ctx, l).status, Status::ToolMissing);
        QCOMPARE(shield->list({ QStringLiteral("/x.cab"), QStringLiteral("installshield") }, {}, ctx, l).status, Status::ToolMissing);
        qunsetenv("QINDAARCHIVE_TOOL_INNOEXTRACT");
        qunsetenv("QINDAARCHIVE_TOOL_UNSHIELD");
    }
};

QTEST_GUILESS_MAIN(TestInstallers)
#include "tst_engine_special_installers.moc"
