// SPDX-License-Identifier: LGPL-3.0-or-later
#include "format_detector.h"
#include "format_registry.h"
#include "test_support.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace qa;

class TestDetector : public QObject {
    Q_OBJECT
private slots:
    void extensions_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("id");
        QTest::newRow("zip") << "a.zip" << "zip";
        QTest::newRow("jar") << "lib.JAR" << "zip";
        QTest::newRow("tgz") << "x.tgz" << "tar.gz";
        QTest::newRow("tar.gz") << "photos.2024.tar.gz" << "tar.gz";
        QTest::newRow("gz") << "log.gz" << "gz";
        QTest::newRow("tar.zst") << "a.tar.zst" << "tar.zst";
        QTest::newRow("tar.Z") << "old.tar.Z" << "tar.Z";
        QTest::newRow("Z") << "old.Z" << "Z";
        QTest::newRow("7z.001") << "big.7z.001" << "7z";
        QTest::newRow("part rar") << "movie.part02.rar" << "rar";
        QTest::newRow("r00") << "movie.r00" << "rar";
        QTest::newRow("z01") << "backup.z01" << "zip";
        QTest::newRow("cbr") << "comic.cbr" << "rar";
        QTest::newRow("deb") << "pkg_1.0_amd64.deb" << "deb";
        QTest::newRow("iso") << "disk.iso" << "iso";
        QTest::newRow("unknown") << "notes.txt" << "";
        QTest::newRow("dotfile") << ".zip" << "";
    }
    void extensions()
    {
        QFETCH(QString, name);
        QFETCH(QString, id);
        QCOMPARE(FormatRegistry::instance().idForFileName(name), id);
    }

    void baseNames()
    {
        const auto &r = FormatRegistry::instance();
        QCOMPARE(r.baseName("photos.tar.gz"), QString("photos"));
        QCOMPARE(r.baseName("Movie.part01.rar"), QString("Movie"));
        QCOMPARE(r.baseName("big.7z.001"), QString("big"));
        QCOMPARE(r.baseName("plain"), QString("plain"));
        QCOMPARE(r.baseName("v1.2.zip"), QString("v1.2"));
    }

    void signatures_data()
    {
        QTest::addColumn<QByteArray>("head");
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("id");
        QTest::newRow("rar5 named zip") << QByteArray("Rar!\x1a\x07\x01\x00xxxx", 12) << "fake.zip" << "rar";
        QTest::newRow("7z") << QByteArray("7z\xbc\xaf\x27\x1c\x00\x04", 8) << "a.bin" << "7z";
        QTest::newRow("zip") << QByteArray("PK\x03\x04\x14\x00", 6) << "doc.odt" << "zip";
        QTest::newRow("deb") << QByteArray("!<arch>\ndebian-binary   ") << "x" << "deb";
        QTest::newRow("cab") << QByteArray("MSCF\0\0\0\0xxxx", 12) << "x" << "cab";
        QTest::newRow("xz") << QByteArray("\xfd" "7zXZ\x00\x00\x04", 8) << "x.xz" << "xz";
        QTest::newRow("tar.xz by ext") << QByteArray("\xfd" "7zXZ\x00\x00\x04", 8) << "x.tar.xz" << "tar.xz";
        QTest::newRow("zstd") << QByteArray("\x28\xb5\x2f\xfd\x00", 5) << "x" << "zst";
        QTest::newRow("lzh") << QByteArray("\x24\x2a-lh5-xxxxxxxx", 15) << "x" << "lha";
        QTest::newRow("brotli by name") << QByteArray("\x8b\x02\x80", 3) << "f.tar.br" << "tar.br";
        QTest::newRow("msi") << QByteArray("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8) << "setup.msi" << "msi";
    }
    void signatures()
    {
        QFETCH(QByteArray, head);
        QFETCH(QString, name);
        QFETCH(QString, id);
        QCOMPARE(FormatDetector::detectBytes(head, {}, name, head.size()).formatId, id);
    }

    void realFiles()
    {
        QTemporaryDir dir;
        const QString src = dir.filePath("src");
        test::makeSampleTree(src, { .symlink = false });
        const QString bsdtar = test::tool("bsdtar");
        if (bsdtar.isEmpty())
            QSKIP("bsdtar missing");
        auto make = [&](const QString &out, const QStringList &flags) {
            QProcess p;
            p.setWorkingDirectory(src);
            p.start(bsdtar, flags + QStringList { "-cf", out, "." });
            QVERIFY(p.waitForFinished());
            QCOMPARE(p.exitCode(), 0);
        };
        make(dir.filePath("t.tar.gz"), { "-z" });
        // misnamed: a tar.gz called .dat is still found by content
        QFile::copy(dir.filePath("t.tar.gz"), dir.filePath("mystery.dat"));
        QCOMPARE(FormatDetector::detect(dir.filePath("mystery.dat")).formatId, QString("tar.gz"));
        make(dir.filePath("t.tar"), {});
        QCOMPARE(FormatDetector::detect(dir.filePath("t.tar")).formatId, QString("tar"));
        // single gz stream
        QFile f(dir.filePath("hello.txt"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("hello\n");
        f.close();
        QProcess gz;
        gz.start("gzip", { "-k", dir.filePath("hello.txt") });
        QVERIFY(gz.waitForFinished());
        QCOMPARE(FormatDetector::detect(dir.filePath("hello.txt.gz")).formatId, QString("gz"));
    }

    void volumes()
    {
        QTemporaryDir dir;
        for (const char *n : { "set.7z.001", "set.7z.002", "set.7z.003", "m.part1.rar", "m.part2.rar",
                               "old.rar", "old.r00", "old.r01", "z.zip", "z.z01" }) {
            QFile f(dir.filePath(n));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QCOMPARE(FormatDetector::discoverVolumes(dir.filePath("set.7z.002")).size(), 3);
        QCOMPARE(FormatDetector::discoverVolumes(dir.filePath("set.7z.002")).first(), dir.filePath("set.7z.001"));
        QCOMPARE(FormatDetector::discoverVolumes(dir.filePath("m.part2.rar")).first(), dir.filePath("m.part1.rar"));
        const QStringList old = FormatDetector::discoverVolumes(dir.filePath("old.r01"));
        QCOMPARE(old, (QStringList { dir.filePath("old.rar"), dir.filePath("old.r00"), dir.filePath("old.r01") }));
        QCOMPARE(FormatDetector::discoverVolumes(dir.filePath("z.zip")).size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestDetector)
#include "tst_detector.moc"
