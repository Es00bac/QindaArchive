// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/engine_factories.h"
#include "format_registry.h"
#include "path_safety.h"
#include "test_support.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace qa;
using namespace qa::test;

namespace {

QList<SourceItem> topLevelItems(const QString &tree)
{
    QList<SourceItem> items;
    const QStringList names = QDir(tree).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QString &n : names)
        items.push_back({ tree + QLatin1Char('/') + n, n });
    return items;
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool run(const QString &program, const QStringList &args, const QString &cwd = {})
{
    QProcess p;
    if (!cwd.isEmpty())
        p.setWorkingDirectory(cwd);
    p.start(program, args);
    return p.waitForFinished(60000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

} // namespace

class TestLibArchive : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> eng = createLibArchiveEngine();
    QTemporaryDir work;

    QString sub(const QString &name)
    {
        const QString d = work.path() + QLatin1Char('/') + name;
        QDir().mkpath(d);
        return d;
    }
    QString freshDir(const QString &name)
    {
        const QString d = work.path() + QLatin1Char('/') + name;
        removeTree(d);
        QDir().mkpath(d);
        return d;
    }
    Result create(const QString &fmt, const QString &archive, const QString &tree, const CompressionOptions &o = {})
    {
        OperationContext ctx;
        CreateRequest r;
        r.archivePath = archive; r.formatId = fmt; r.items = topLevelItems(tree); r.options = o;
        QFile::remove(archive);
        return eng->create(r, ctx);
    }
    Result extractTo(const QString &archive, const QString &fmt, const QString &dest, const QString &pw = {},
                     const QStringList &entries = {})
    {
        OperationContext ctx;
        ExtractRequest r;
        r.archive = { archive, fmt }; r.destination = dest; r.password = pw; r.entries = entries;
        return eng->extract(r, ctx);
    }
    Result listOf(const QString &archive, const QString &fmt, ArchiveListing &out, const QString &pw = {})
    {
        OperationContext ctx;
        return eng->list({ archive, fmt }, pw, ctx, out);
    }

private slots:
    void initTestCase() { QVERIFY(work.isValid()); }

    void probeAndCapabilities()
    {
        const EngineStatus s = eng->probe();
        QVERIFY(s.available);
        QVERIFY(s.version.contains(QLatin1String("libarchive")));
        QVERIFY(eng->capabilities(QStringLiteral("zip")).testFlag(Capability::Encrypt));
        QVERIFY(!eng->capabilities(QStringLiteral("7z")).testFlag(Capability::Encrypt));
        QVERIFY(!eng->capabilities(QStringLiteral("gz")).testFlag(Capability::Add));
        QVERIFY(eng->capabilities(QStringLiteral("tar.gz")).testFlag(Capability::Rename));
        QCOMPARE(eng->capabilities(QStringLiteral("msi")), Capabilities(Capability::None));
        QVERIFY(eng->capabilities(QStringLiteral("rar")).testFlag(Capability::Extract));
        QVERIFY(!eng->capabilities(QStringLiteral("rar")).testFlag(Capability::Create));
    }

    void roundTrip_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::addColumn<QString>("ext");
        QTest::addColumn<bool>("symlinks");
        QTest::addColumn<int>("level");
        for (const char *id : { "zip", "7z", "tar", "tar.gz", "tar.xz", "tar.zst", "tar.bz2", "tar.lz4",
                                "tar.lzma", "tar.lz", "tar.lzo", "tar.br", "tar.Z", "cpio", "iso", "xar" })
            QTest::newRow(id) << id << id << true << -1;
        QTest::newRow("zip store") << "zip" << "zip" << true << 0;
        QTest::newRow("zip 9") << "zip" << "zip" << true << 9;
        QTest::newRow("7z 9") << "7z" << "7z" << true << 9;
        QTest::newRow("tar.zst 9") << "tar.zst" << "tar.zst" << true << 9;
        QTest::newRow("tar.xz 0") << "tar.xz" << "tar.xz" << true << 0;
        QTest::newRow("tar.br 9") << "tar.br" << "tar.br" << true << 9;
    }
    void roundTrip()
    {
        QFETCH(QString, fmt);
        QFETCH(QString, ext);
        QFETCH(bool, symlinks);
        QFETCH(int, level);
        if (!(eng->capabilities(fmt) & Capability::Create))
            QSKIP("not available");
        const QString tree = freshDir(QStringLiteral("rt-src"));
        const QStringList expected = makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/a b.") + ext;
        CompressionOptions o;
        o.level = level;
        const Result cr = create(fmt, archive, tree, o);
        QVERIFY2(cr.ok(), qPrintable(cr.message));
        QVERIFY(QFileInfo(archive).size() > 0);

        ArchiveListing listing;
        const Result lr = listOf(archive, fmt, listing);
        QVERIFY2(lr.ok(), qPrintable(lr.message));
        const QSet<QString> paths = listingPaths(listing);
        for (const QString &e : expected)
            QVERIFY2(paths.contains(e), qPrintable(QStringLiteral("missing in listing: ") + e));
        for (const ArchiveEntry &e : std::as_const(listing.entries)) {
            if (e.path == QLatin1String("docs"))
                QVERIFY(e.isDir);
            if (e.path == QLatin1String("hello.txt")) {
                QCOMPARE(e.size, qint64(16));
                QVERIFY(!e.isDir);
            }
            if (e.path == QLatin1String("link-to-hello") && symlinks)
                QVERIFY(e.isSymlink);
        }
        QVERIFY(listing.info.physicalSize > 0);

        OperationContext tctx;
        const Result tr = eng->test({ archive, fmt }, {}, tctx);
        QVERIFY2(tr.ok(), qPrintable(tr.message));

        const QString dest = freshDir(QStringLiteral("rt-dst"));
        const Result er = extractTo(archive, fmt, dest);
        QVERIFY2(er.ok(), qPrintable(er.message));
        CompareOptions co;
        co.times = fmt != QLatin1String("iso");
        const QString diff = compareTrees(tree, dest, co);
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
    }

    void warcCreatesAndLists()
    {
        const QString tree = freshDir(QStringLiteral("warc-src"));
        makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/a.warc");
        const Result cr = create(QStringLiteral("warc"), archive, tree);
        QVERIFY2(cr.ok(), qPrintable(cr.message));
        ArchiveListing l;
        const Result lr = listOf(archive, QStringLiteral("warc"), l);
        QVERIFY2(lr.ok(), qPrintable(lr.message));
        QVERIFY(!l.entries.isEmpty());
    }

    void arFlat()
    {
        const QString tree = freshDir(QStringLiteral("ar-src"));
        QFile f(tree + QStringLiteral("/one.txt")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("first\n"); f.close();
        QFile g(tree + QStringLiteral("/a-rather-long-file-name-for-ar.txt")); QVERIFY(g.open(QIODevice::WriteOnly));
        g.write(QByteArray(5000, 'q')); g.close();
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/lib.a");
        const Result cr = create(QStringLiteral("ar"), archive, tree);
        QVERIFY2(cr.ok(), qPrintable(cr.message));
        const QString dest = freshDir(QStringLiteral("ar-dst"));
        const Result er = extractTo(archive, QStringLiteral("ar"), dest);
        QVERIFY2(er.ok(), qPrintable(er.message));
        const QString diff = compareTrees(tree, dest, { false, false, false, false });
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
        // folders are refused with a clear message
        const QString tree2 = freshDir(QStringLiteral("ar-src2"));
        makeSampleTree(tree2);
        const Result bad = create(QStringLiteral("ar"), sub(QStringLiteral("out")) + QStringLiteral("/bad.a"), tree2);
        QCOMPARE(bad.status, Status::Failed);
    }

    void singleFile_data()
    {
        QTest::addColumn<QString>("fmt");
        for (const char *id : { "gz", "xz", "zst", "bz2", "br", "lz4", "lzma", "lz", "Z", "lzo" })
            QTest::newRow(id) << id;
    }
    void singleFile()
    {
        QFETCH(QString, fmt);
        if (!(eng->capabilities(fmt) & Capability::Create))
            QSKIP("not available");
        const QString src = freshDir(QStringLiteral("sf-src"));
        const QByteArray payload = QByteArray("single file payload\n").repeated(2000);
        QFile f(src + QStringLiteral("/report.txt")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(payload); f.close();
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/report.txt.") + fmt;
        const Result cr = create(fmt, archive, src);
        QVERIFY2(cr.ok(), qPrintable(cr.message));
        QVERIFY(QFileInfo(archive).size() > 0);
        ArchiveListing l;
        const Result lr = listOf(archive, fmt, l);
        QVERIFY2(lr.ok(), qPrintable(lr.message));
        QCOMPARE(l.entries.size(), 1);
        QCOMPARE(l.entries.first().path, QStringLiteral("report.txt"));
        const QString dest = freshDir(QStringLiteral("sf-dst"));
        const Result er = extractTo(archive, fmt, dest);
        QVERIFY2(er.ok(), qPrintable(er.message));
        QCOMPARE(readAll(dest + QStringLiteral("/report.txt")), payload);
        OperationContext ctx;
        QVERIFY(eng->test({ archive, fmt }, {}, ctx).ok());
    }

    void singleFileRejectsFolders()
    {
        const QString tree = freshDir(QStringLiteral("sf-bad"));
        makeSampleTree(tree);
        const Result r = create(QStringLiteral("gz"), sub(QStringLiteral("out")) + QStringLiteral("/x.gz"), tree);
        QCOMPARE(r.status, Status::Failed);
        QVERIFY(!r.message.isEmpty());
        QVERIFY(!QFileInfo::exists(sub(QStringLiteral("out")) + QStringLiteral("/x.gz")));
    }

    void zipPasswords_data()
    {
        QTest::addColumn<QString>("method");
        QTest::newRow("aes256") << "aes256";
        QTest::newRow("zipcrypto") << "zipcrypto";
    }
    void zipPasswords()
    {
        QFETCH(QString, method);
        const QString tree = freshDir(QStringLiteral("pw-src"));
        makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/secret-") + method + QStringLiteral(".zip");
        CompressionOptions o;
        o.password = QStringLiteral("s3cret ünï");
        o.encryptionMethod = method;
        const Result cr = create(QStringLiteral("zip"), archive, tree, o);
        QVERIFY2(cr.ok(), qPrintable(cr.message));

        ArchiveListing l;
        QVERIFY2(listOf(archive, QStringLiteral("zip"), l).ok(), "lists without password");
        QVERIFY(l.info.encryptedEntries);
        bool anyEnc = false;
        for (const auto &e : std::as_const(l.entries))
            anyEnc = anyEnc || e.encrypted;
        QVERIFY(anyEnc);

        QCOMPARE(extractTo(archive, QStringLiteral("zip"), freshDir(QStringLiteral("pw-d1"))).status, Status::PasswordRequired);
        QCOMPARE(extractTo(archive, QStringLiteral("zip"), freshDir(QStringLiteral("pw-d2")), QStringLiteral("nope")).status,
                 Status::WrongPassword);
        OperationContext c1, c2, c3;
        QCOMPARE(eng->test({ archive, QStringLiteral("zip") }, {}, c1).status, Status::PasswordRequired);
        QCOMPARE(eng->test({ archive, QStringLiteral("zip") }, QStringLiteral("nope"), c2).status, Status::WrongPassword);
        QVERIFY(eng->test({ archive, QStringLiteral("zip") }, o.password, c3).ok());
        const QString dest = freshDir(QStringLiteral("pw-d3"));
        const Result er = extractTo(archive, QStringLiteral("zip"), dest, o.password);
        QVERIFY2(er.ok(), qPrintable(er.message));
        QVERIFY2(compareTrees(tree, dest).isEmpty(), qPrintable(compareTrees(tree, dest)));
    }

    void sevenZipPasswordCreateUnsupported()
    {
        const QString tree = freshDir(QStringLiteral("p7-src"));
        makeSampleTree(tree);
        CompressionOptions o;
        o.password = QStringLiteral("x");
        const Result r = create(QStringLiteral("7z"), sub(QStringLiteral("out")) + QStringLiteral("/p.7z"), tree, o);
        QCOMPARE(r.status, Status::Unsupported);
    }

    void partialExtract()
    {
        const QString tree = freshDir(QStringLiteral("pe-src"));
        makeSampleTree(tree);
        for (const char *fmt : { "zip", "tar.gz", "7z" }) {
            const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/pe.") + QString::fromLatin1(fmt);
            QVERIFY(create(QString::fromLatin1(fmt), archive, tree).ok());
            const QString dest = freshDir(QStringLiteral("pe-dst"));
            const Result r = extractTo(archive, QString::fromLatin1(fmt), dest, {},
                                       { QStringLiteral("docs"), QStringLiteral("docs/readme.md"),
                                         QStringLiteral("hello.txt") });
            QVERIFY2(r.ok(), qPrintable(r.message));
            QVERIFY(QFileInfo(dest + QStringLiteral("/hello.txt")).isFile());
            QVERIFY(QFileInfo(dest + QStringLiteral("/docs/readme.md")).isFile());
            QVERIFY(!QFileInfo::exists(dest + QStringLiteral("/with space.txt")));
            QVERIFY(!QFileInfo::exists(dest + QStringLiteral("/docs/nested")));
            const Result nf = extractTo(archive, QString::fromLatin1(fmt), freshDir(QStringLiteral("pe-dst2")), {},
                                        { QStringLiteral("does/not/exist") });
            QCOMPARE(nf.status, Status::NotFound);
        }
    }

    void update_data()
    {
        QTest::addColumn<QString>("fmt");
        for (const char *id : { "zip", "tar.gz", "tar", "7z", "cpio", "xar" })
            QTest::newRow(id) << id;
    }
    void update()
    {
        QFETCH(QString, fmt);
        const QString tree = freshDir(QStringLiteral("up-src"));
        makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/up.") + fmt;
        QVERIFY(create(fmt, archive, tree).ok());
        const QString extra = freshDir(QStringLiteral("up-extra"));
        QFile f(extra + QStringLiteral("/new file.txt")); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("brand new\n"); f.close();
        QFile h(extra + QStringLiteral("/hello.txt")); QVERIFY(h.open(QIODevice::WriteOnly)); h.write("replaced\n"); h.close();

        UpdateRequest u;
        u.archive = { archive, fmt };
        u.deletes = { QStringLiteral("with space.txt"), QStringLiteral("docs/nested") };
        u.renames = { { QStringLiteral("docs"), QStringLiteral("documents") },
                      { QStringLiteral("script.sh"), QStringLiteral("bin run.sh") } };
        u.newFolders = { QStringLiteral("brand/new folder") };
        u.adds = { { extra + QStringLiteral("/new file.txt"), QStringLiteral("added/new file.txt") },
                   { extra + QStringLiteral("/hello.txt"), QStringLiteral("hello.txt") } };
        OperationContext ctx;
        const Result r = eng->update(u, ctx);
        QVERIFY2(r.ok(), qPrintable(r.message));

        ArchiveListing l;
        QVERIFY2(listOf(archive, fmt, l).ok(), "list after update");
        const QSet<QString> p = listingPaths(l);
        QVERIFY(p.contains(QStringLiteral("documents/readme.md")));
        QVERIFY(!p.contains(QStringLiteral("docs/readme.md")));
        QVERIFY(!p.contains(QStringLiteral("with space.txt")));
        QVERIFY(!p.contains(QStringLiteral("documents/nested/notes.txt")));
        QVERIFY(p.contains(QStringLiteral("bin run.sh")));
        QVERIFY(p.contains(QStringLiteral("brand/new folder")));
        QVERIFY(p.contains(QStringLiteral("added/new file.txt")));
        QVERIFY(p.contains(QString::fromUtf8("ünïcødé ✓.txt")));
        const QString dest = freshDir(QStringLiteral("up-dst"));
        QVERIFY(extractTo(archive, fmt, dest).ok());
        QCOMPARE(readAll(dest + QStringLiteral("/hello.txt")), QByteArray("replaced\n"));
        QCOMPARE(readAll(dest + QStringLiteral("/added/new file.txt")), QByteArray("brand new\n"));
        QVERIFY(QFileInfo(dest + QStringLiteral("/brand/new folder")).isDir());
        QVERIFY(QFileInfo(dest + QStringLiteral("/bin run.sh")).isExecutable());
        // no leftover temp files
        QCOMPARE(QDir(QFileInfo(archive).absolutePath()).entryList(QDir::Files | QDir::Hidden).filter(
                     QStringLiteral("qa-tmp")).size(), 0);
    }

    void updateEncryptedZip()
    {
        const QString tree = freshDir(QStringLiteral("uz-src"));
        makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/uz.zip");
        CompressionOptions o;
        o.password = QStringLiteral("pw1");
        QVERIFY(create(QStringLiteral("zip"), archive, tree, o).ok());
        UpdateRequest u;
        u.archive = { archive, QStringLiteral("zip") };
        u.deletes = { QStringLiteral("hello.txt") };
        OperationContext c1;
        QCOMPARE(eng->update(u, c1).status, Status::PasswordRequired);
        u.password = QStringLiteral("pw1");
        u.options.password = u.password;
        OperationContext c2;
        const Result r = eng->update(u, c2);
        QVERIFY2(r.ok(), qPrintable(r.message));
        OperationContext c3;
        QVERIFY(eng->test({ archive, QStringLiteral("zip") }, u.password, c3).ok());
    }
};

QTEST_GUILESS_MAIN(TestLibArchive)
#include "tst_engine_libarchive.moc"
