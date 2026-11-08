// SPDX-License-Identifier: LGPL-3.0-or-later
// unar is not installed on the development machine: the JSON parser and error mapping are
// tested with embedded sample documents (shape documented in unar_parse.cpp), live tests skip.
#include "engines/engine_factories.h"
#include "engines/unar_internal.h"
#include "format_registry.h"
#include "test_support.h"
#include <QtTest>

using namespace qa;

namespace {
const char *kJson = R"({
 "lsarFormatName": "StuffIt",
 "lsarEncrypted": 1,
 "lsarProperties": { "XADCommentField": "hello comment", "XADArchiveNameKey": "x.sit" },
 "lsarContents": [
  { "XADFileName": "dir", "XADIsDirectory": 1, "XADIndex": 0, "XADFileSize": 0,
    "XADLastModificationDate": "2008-05-12 11:23:44 +0000" },
  { "XADFileName": "dir/read me.txt", "XADFileSize": 120, "XADCompressedSize": 80, "XADIndex": 1,
    "XADLastModificationDate": "2008-05-12 11:23:44 +0200", "XADCompressionName": "Deflate",
    "XADPosixPermissions": 420, "XADIsEncrypted": true, "XADCRC32": 3735928559 },
  { "XADFileName": "./dir/ünï.lnk", "XADIsLink": 1, "XADLinkDestination": "read me.txt", "XADIndex": 2,
    "XADFileSize": "11" }
 ]
})";
}

class TestEngineUnar : public QObject {
    Q_OBJECT
private slots:
    void parseSampleJson()
    {
        // lsar can print a warning line before the JSON document
        const unar::LsarListing p = unar::parseLsarJson(QByteArray("warning: something\n") + kJson);
        QVERIFY2(p.valid, qPrintable(p.error));
        QCOMPARE(p.info.formatName, QStringLiteral("StuffIt"));
        QVERIFY(p.info.encryptedEntries);
        QCOMPARE(p.info.comment, QStringLiteral("hello comment"));
        QCOMPARE(p.entries.size(), 3);
        QVERIFY(p.entries[0].isDir);
        QCOMPARE(p.entries[0].index, 0);
        const ArchiveEntry &f = p.entries[1];
        QCOMPARE(f.path, QStringLiteral("dir/read me.txt"));
        QCOMPARE(f.size, qint64(120));
        QCOMPARE(f.packedSize, qint64(80));
        QCOMPARE(f.mode & 0777u, 0644u);
        QVERIFY(f.encrypted);
        QCOMPARE(f.method, QStringLiteral("Deflate"));
        QCOMPARE(f.crc, QStringLiteral("DEADBEEF"));
        QCOMPARE(f.modified.toUTC(), QDateTime(QDate(2008, 5, 12), QTime(9, 23, 44), QTimeZone::UTC));
        QVERIFY(p.entries[2].isSymlink);
        QCOMPARE(p.entries[2].path, QString::fromUtf8("dir/ünï.lnk"));
        QCOMPARE(p.entries[2].linkTarget, QStringLiteral("read me.txt"));
        QCOMPARE(p.entries[2].size, qint64(11));
    }

    void parseGarbage()
    {
        QVERIFY(!unar::parseLsarJson("not json").valid);
        QVERIFY(!unar::parseLsarJson("").valid);
        const auto empty = unar::parseLsarJson("{\"lsarContents\": []}");
        QVERIFY(empty.valid);
        QVERIFY(empty.entries.isEmpty());
    }

    void dates()
    {
        QVERIFY(!unar::parseLsarDate(QString()).isValid());
        QCOMPARE(unar::parseLsarDate(QStringLiteral("2020-01-02 03:04:05 -0130")).toUTC().time(), QTime(4, 34, 5));
        QVERIFY(unar::parseLsarDate(QStringLiteral("2020-01-02T03:04:05Z")).isValid());
    }

    void failureMapping()
    {
        using S = Status;
        QCOMPARE(unar::mapUnarFailure(2, "This archive requires a password", false, "").status, S::PasswordRequired);
        QCOMPARE(unar::mapUnarFailure(1, "Failed! (Wrong password?)", true, "").status, S::WrongPassword);
        QCOMPARE(unar::mapUnarFailure(2, "Couldn't recognize the archive format.", false, "").status, S::Unsupported);
        QCOMPARE(unar::mapUnarFailure(1, "Failed! (Checksum error)", false, "").status, S::Corrupt);
        QCOMPARE(unar::mapUnarFailure(1, "boom", false, "").status, S::Failed);
    }

    void capabilitiesFollowRegistry()
    {
        auto engine = createUnarEngine();
        QCOMPARE(engine->id(), QStringLiteral("unar"));
        const EngineStatus st = engine->probe();
        int formats = 0;
        for (const FormatSpec &f : FormatRegistry::instance().formats()) {
            const Capabilities c = engine->capabilities(f.id);
            if (f.readEngines.contains(QStringLiteral("unar"))) {
                ++formats;
                if (st.available) {
                    QVERIFY2(c.testFlag(Capability::List) && c.testFlag(Capability::Extract), qPrintable(f.id));
                    QVERIFY(!c.testFlag(Capability::Create));
                } else {
                    QCOMPARE(c, Capabilities(Capability::None));
                }
            } else {
                QCOMPARE(c, Capabilities(Capability::None));
            }
        }
        QVERIFY(formats > 10);
        if (!st.available) {
            QCOMPARE(st.missingHint, QStringLiteral("Install app-arch/unar"));
            OperationContext ctx;
            ArchiveListing l;
            QCOMPARE(engine->list({ QStringLiteral("/tmp/x.sit"), QStringLiteral("sit") }, QString(), ctx, l).status,
                     Status::ToolMissing);
        }
    }

    void liveListAndExtract()
    {
        auto engine = createUnarEngine();
        if (!engine->probe().available)
            QSKIP("unar/lsar are not installed (Install app-arch/unar): live listing, extraction, passwords untested");
        // With unar present: round-trip a tar made by the system tar.
        QTemporaryDir dir;
        test::makeSampleTree(dir.filePath(QStringLiteral("t")), {});
        QProcess tar;
        tar.start(test::tool(QStringLiteral("tar")), { QStringLiteral("-C"), dir.filePath(QStringLiteral("t")), QStringLiteral("-cf"),
                                                       dir.filePath(QStringLiteral("a.tar")), QStringLiteral(".") });
        QVERIFY(tar.waitForFinished());
        OperationContext ctx;
        ArchiveListing l;
        QVERIFY(engine->list({ dir.filePath(QStringLiteral("a.tar")), QStringLiteral("tar") }, QString(), ctx, l).ok());
        QVERIFY(!l.entries.isEmpty());
        QTemporaryDir out;
        ExtractRequest req;
        req.archive = { dir.filePath(QStringLiteral("a.tar")), QStringLiteral("tar") };
        req.destination = out.path();
        QVERIFY(engine->extract(req, ctx).ok());
        QVERIFY(QFileInfo(out.filePath(QStringLiteral("hello.txt"))).exists());
    }
};

QTEST_GUILESS_MAIN(TestEngineUnar)
#include "tst_engine_unar.moc"
