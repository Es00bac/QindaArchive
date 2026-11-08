// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engines/engine_factories.h"
#include "path_safety.h"
#include "process_runner.h"
#include "test_support.h"
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtConcurrent>
#include <QtTest>

using namespace qa;
using namespace qa::test;

namespace {

QList<SourceItem> topItems(const QString &root)
{
    QList<SourceItem> items;
    const QDir d(root);
    for (const QString &n : d.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name))
        items << SourceItem { d.absoluteFilePath(n), n };
    return items;
}

QByteArray readFile(const QString &p)
{
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<unreadable>");
}

void writeFile(const QString &p, const QByteArray &d)
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(p));
    f.write(d);
}

// Runs a helper tool; returns true on exit code 0.
bool sh(const QString &program, const QStringList &args, const QString &cwd = {})
{
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.start(program, args);
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

} // namespace

class TestSevenZipEngine : public QObject {
    Q_OBJECT
    std::unique_ptr<Engine> e = createSevenZipEngine();
    QTemporaryDir tmp;
    QString src;      // sample tree

    QString dir(const QString &name) { QDir().mkpath(tmp.filePath(name)); return tmp.filePath(name); }

    Result create(const QString &fmt, const QString &out, const QList<SourceItem> &items,
                  CompressionOptions o = {}, OperationContext *ctxp = nullptr)
    {
        CreateRequest r;
        r.archivePath = out; r.formatId = fmt; r.items = items; r.options = o;
        OperationContext local;
        return e->create(r, ctxp ? *ctxp : local);
    }
    Result list(const QString &path, const QString &pw, ArchiveListing &l, const QString &fmt = {})
    {
        OperationContext ctx;
        return e->list({ path, fmt }, pw, ctx, l);
    }
    Result extract(const QString &path, const QString &dest, const QString &pw = {}, const QStringList &entries = {})
    {
        QDir().mkpath(dest);
        ExtractRequest r;
        r.archive = { path, {} }; r.destination = dest; r.password = pw; r.entries = entries;
        OperationContext ctx;
        return e->extract(r, ctx);
    }
    Result update(const QString &path, const UpdateRequest &base, const QString &pw = {})
    {
        UpdateRequest r = base;
        r.archive = { path, {} };
        r.password = pw;
        OperationContext ctx;
        return e->update(r, ctx);
    }
    static const ArchiveEntry *find(const ArchiveListing &l, const QString &p)
    {
        for (const ArchiveEntry &x : l.entries)
            if (x.path == p) return &x;
        return nullptr;
    }
    QString archiveInDir(const QString &name) { return tmp.filePath(name); }

private slots:
    void initTestCase()
    {
        if (!e->probe().available)
            QSKIP("7-Zip not installed");
        QVERIFY(tmp.isValid());
        src = dir(QStringLiteral("src"));
        makeSampleTree(src);
    }

    void probeAndCapabilities()
    {
        const EngineStatus s = e->probe();
        QVERIFY(s.available);
        QVERIFY(!s.version.isEmpty());
        QVERIFY(!s.programs.isEmpty());
        const Capabilities c7 = e->capabilities(QStringLiteral("7z"));
        QVERIFY(c7.testFlag(Capability::EncryptHeaders) && c7.testFlag(Capability::Solid) && c7.testFlag(Capability::Volumes));
        QVERIFY(!e->capabilities(QStringLiteral("zip")).testFlag(Capability::EncryptHeaders));
        QVERIFY(e->capabilities(QStringLiteral("tar")).testFlag(Capability::Rename));
        QVERIFY(!e->capabilities(QStringLiteral("tar.gz")).testFlag(Capability::List));
        QVERIFY(e->capabilities(QStringLiteral("iso")).testFlag(Capability::Extract));
        QVERIFY(!e->capabilities(QStringLiteral("iso")).testFlag(Capability::Create));
        const Capabilities rar = e->capabilities(QStringLiteral("rar"));
        QVERIFY(rar.testFlag(Capability::List));
        if (!s.notes.isEmpty())
            QVERIFY(!rar.testFlag(Capability::Extract) && !rar.testFlag(Capability::Test));
    }

    void roundTrip_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::newRow("7z") << "7z";
        QTest::newRow("zip") << "zip";
        QTest::newRow("tar") << "tar";
        QTest::newRow("wim") << "wim";
    }
    void roundTrip()
    {
        QFETCH(QString, fmt);
        const QString arc = archiveInDir(QStringLiteral("rt.") + fmt);
        CompressionOptions o; o.level = 5; o.threads = 2;
        const Result cr = create(fmt, arc, topItems(src), o);
        QVERIFY2(cr.ok(), qPrintable(cr.message + cr.details));
        QVERIFY(QFileInfo::exists(arc));
        QStringList leftovers = QDir(tmp.path()).entryList({ QStringLiteral(".qa-*") }, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        QVERIFY2(leftovers.isEmpty(), qPrintable(leftovers.join(',')));

        ArchiveListing l;
        const Result lr = list(arc, {}, l);
        QVERIFY2(lr.ok(), qPrintable(lr.message));
        QCOMPARE(l.info.engineId, QStringLiteral("7zip"));
        QCOMPARE(l.info.formatName.toLower(), fmt);
        QVERIFY(l.info.physicalSize > 0);
        const QSet<QString> got = listingPaths(l);
        for (const QString &p : { QStringLiteral("hello.txt"), QStringLiteral("docs/nested/deep/data.bin"),
                                  QStringLiteral("with space.txt"), QString::fromUtf8("ünïcødé ✓.txt"), QStringLiteral("empty-dir") })
            QVERIFY2(got.contains(p), qPrintable(p));
        const ArchiveEntry *hello = find(l, QStringLiteral("hello.txt"));
        QVERIFY(hello && !hello->isDir && hello->size == 16);
        QVERIFY(hello->modified.isValid());
        QVERIFY(find(l, QStringLiteral("docs"))->isDir);
        QVERIFY(find(l, QStringLiteral("empty-dir"))->isDir);
        if (fmt != QLatin1String("wim")) {
            const ArchiveEntry *sh = find(l, QStringLiteral("script.sh"));
            QVERIFY(sh && (sh->mode & 0100));
            const ArchiveEntry *ln = find(l, QStringLiteral("link-to-hello"));
            QVERIFY(ln && ln->isSymlink);
        }
        if (fmt == QLatin1String("7z"))
            QVERIFY(l.info.solid);

        ArchiveListing again;
        OperationContext tctx;
        QVERIFY2(e->test({ arc, {} }, {}, tctx).ok(), "test()");

        const QString out = dir(QStringLiteral("out-") + fmt);
        const Result xr = extract(arc, out);
        QVERIFY2(xr.ok(), qPrintable(xr.message + xr.details));
        CompareOptions co; co.symlinks = fmt != QLatin1String("wim"); co.execBit = fmt != QLatin1String("wim");
        QCOMPARE(compareTrees(src, out, co), QString());
    }

    void createOptions()
    {
        // method / level / solid combinations must produce readable archives
        struct Case { QString fmt, method; int level; bool solid; };
        const QList<Case> cases = { { "7z", "ppmd", 9, false }, { "7z", "lzma", 1, true }, { "7z", "bzip2", 5, true },
                                    { "7z", "deflate", 3, true }, { "zip", "bzip2", 9, true }, { "zip", "lzma", 5, true },
                                    { "zip", "ppmd", 5, true }, { "zip", "deflate64", 5, true }, { "zip", "deflate", 0, true } };
        int n = 0;
        for (const Case &c : cases) {
            const QString arc = archiveInDir(QStringLiteral("opt%1.%2").arg(n++).arg(c.fmt));
            CompressionOptions o; o.method = c.method; o.level = c.level; o.solid = c.solid;
            const Result cr = create(c.fmt, arc, topItems(src), o);
            QVERIFY2(cr.ok() && cr.warnings.isEmpty(), qPrintable(c.fmt + c.method + cr.message + cr.warnings.join(';')));
            const QString out = dir(QStringLiteral("optout%1").arg(n));
            QVERIFY2(extract(arc, out).ok(), qPrintable(c.fmt + c.method));
            QCOMPARE(compareTrees(src, out), QString());
        }
        // bad method -> warning but still created
        CompressionOptions o; o.method = "nonsense";
        const Result cr = create(QStringLiteral("zip"), archiveInDir(QStringLiteral("warn.zip")), topItems(src), o);
        QVERIFY(cr.ok() && !cr.warnings.isEmpty());
        // wim cannot compress
        CompressionOptions w; w.level = 5;
        QVERIFY(!create(QStringLiteral("wim"), archiveInDir(QStringLiteral("warn.wim")), topItems(src), w).warnings.isEmpty());
        // password on tar: Unsupported
        CompressionOptions p; p.password = "x";
        QCOMPARE(create(QStringLiteral("tar"), archiveInDir(QStringLiteral("pw.tar")), topItems(src), p).status, Status::Unsupported);
        // existing target is refused
        QVERIFY(!create(QStringLiteral("zip"), archiveInDir(QStringLiteral("warn.zip")), topItems(src)).ok());
        // symlinks followed when storeSymlinks is false
        CompressionOptions nl; nl.storeSymlinks = false;
        const QString arc = archiveInDir(QStringLiteral("nolink.7z"));
        QVERIFY(create(QStringLiteral("7z"), arc, topItems(src), nl).ok());
        ArchiveListing l;
        QVERIFY(list(arc, {}, l).ok());
        QVERIFY(!find(l, QStringLiteral("link-to-hello"))->isSymlink);
    }

    void singleStreamFormats_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::newRow("gz") << "gz";
        QTest::newRow("bz2") << "bz2";
        QTest::newRow("xz") << "xz";
    }
    void singleStreamFormats()
    {
        QFETCH(QString, fmt);
        const QString arc = archiveInDir(QStringLiteral("hello.txt.") + fmt);
        const Result cr = create(fmt, arc, { { src + "/hello.txt", "hello.txt" } });
        QVERIFY2(cr.ok(), qPrintable(cr.message + cr.details));
        ArchiveListing l;
        QVERIFY(list(arc, {}, l).ok());
        QCOMPARE(l.entries.size(), 1);
        const QString out = dir(QStringLiteral("ss-") + fmt);
        QVERIFY(extract(arc, out).ok());
        QCOMPARE(readFile(out + "/" + l.entries.first().path), readFile(src + "/hello.txt"));
        // directories are Unsupported
        QCOMPARE(create(fmt, archiveInDir(QStringLiteral("dir.") + fmt), { { src + "/docs", "docs" } }).status, Status::Unsupported);
    }

    void encryptedHeaders7z()
    {
        const QString arc = archiveInDir(QStringLiteral("enc.7z"));
        CompressionOptions o; o.password = "s3cret ✓"; o.encryptHeaders = true;
        QVERIFY(create(QStringLiteral("7z"), arc, topItems(src), o).ok());
        ArchiveListing l;
        QCOMPARE(list(arc, {}, l).status, Status::PasswordRequired);
        QCOMPARE(list(arc, "wrong", l).status, Status::WrongPassword);
        const Result ok = list(arc, "s3cret ✓", l);
        QVERIFY2(ok.ok(), qPrintable(ok.message));
        QVERIFY(l.info.encryptedHeaders && l.info.encryptedEntries);
        QVERIFY(find(l, QStringLiteral("hello.txt"))->encrypted);
        QCOMPARE(extract(arc, dir(QStringLiteral("e1"))).status, Status::PasswordRequired);
        QCOMPARE(extract(arc, dir(QStringLiteral("e2")), "nope").status, Status::WrongPassword);
        const QString out = dir(QStringLiteral("e3"));
        QVERIFY(extract(arc, out, "s3cret ✓").ok());
        QCOMPARE(compareTrees(src, out), QString());
        OperationContext ctx;
        QCOMPARE(e->test({ arc, {} }, "bad", ctx).status, Status::WrongPassword);
        QVERIFY(e->test({ arc, {} }, "s3cret ✓", ctx).ok());
    }

    void encryptedDataOnly_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::addColumn<QString>("method");
        QTest::newRow("7z") << "7z" << "";
        QTest::newRow("zip-aes") << "zip" << "aes256";
        QTest::newRow("zip-zipcrypto") << "zip" << "zipcrypto";
    }
    void encryptedDataOnly()
    {
        QFETCH(QString, fmt);
        QFETCH(QString, method);
        const QString arc = archiveInDir(QStringLiteral("encd-%1-%2").arg(fmt, method) + "." + fmt);
        CompressionOptions o; o.password = "pw"; o.encryptionMethod = method;
        QVERIFY(create(fmt, arc, topItems(src), o).ok());
        ArchiveListing l;
        QVERIFY(list(arc, {}, l).ok());         // names are visible without a password
        QVERIFY(l.info.encryptedEntries && !l.info.encryptedHeaders);
        QVERIFY(find(l, QStringLiteral("hello.txt"))->encrypted);
        QCOMPARE(extract(arc, dir(QStringLiteral("d1") + fmt + method)).status, Status::PasswordRequired);
        QCOMPARE(extract(arc, dir(QStringLiteral("d2") + fmt + method), "bad").status, Status::WrongPassword);
        const QString out = dir(QStringLiteral("d3") + fmt + method);
        QVERIFY(extract(arc, out, "pw").ok());
        QCOMPARE(compareTrees(src, out), QString());
        if (method == QLatin1String("aes256") || method == QLatin1String("zipcrypto"))
            QVERIFY(find(l, QStringLiteral("hello.txt"))->method.contains(method == "aes256" ? "AES" : "ZipCrypto"));
    }

    void partialExtract_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::newRow("7z") << "7z";
        QTest::newRow("zip") << "zip";
        QTest::newRow("tar") << "tar";
    }
    void partialExtract()
    {
        QFETCH(QString, fmt);
        const QString arc = archiveInDir(QStringLiteral("part.") + fmt);
        QVERIFY(create(fmt, arc, topItems(src)).ok());
        const QString out = dir(QStringLiteral("po-") + fmt);
        // a folder with all descendants + a file with a space + a wildcard-looking request
        const QStringList want = { "docs", "docs/nested", "docs/nested/deep", "docs/nested/deep/data.bin",
                                   "docs/nested/notes.txt", "docs/readme.md", "with space.txt" };
        QVERIFY(extract(arc, out, {}, want).ok());
        QVERIFY(QFileInfo::exists(out + "/docs/nested/deep/data.bin"));
        QVERIFY(QFileInfo::exists(out + "/with space.txt"));
        QVERIFY(!QFileInfo::exists(out + "/hello.txt"));
        QVERIFY(!QFileInfo::exists(out + "/script.sh"));
        QCOMPARE(readFile(out + "/docs/readme.md"), readFile(src + "/docs/readme.md"));
        const QString out2 = dir(QStringLiteral("po2-") + fmt);
        QVERIFY(extract(arc, out2, {}, { "*" }).status != Status::Ok);   // -spd: "*" is a literal name
        QVERIFY(!QFileInfo::exists(out2 + "/hello.txt"));
    }

    void archivePathPrefix_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::newRow("7z") << "7z";
        QTest::newRow("zip") << "zip";
        QTest::newRow("tar") << "tar";
        QTest::newRow("wim") << "wim";
    }
    void archivePathPrefix()
    {
        QFETCH(QString, fmt);
        const QString other = dir(QStringLiteral("other-") + fmt);
        writeFile(other + "/hello.txt", "other hello");     // same basename, different parent
        const QList<SourceItem> items = { { src + "/hello.txt", "a/b/hello.txt" }, { other + "/hello.txt", "hello.txt" },
                                          { src + "/docs", "x/docs-copy" }, { src + "/with space.txt", "with space.txt" } };
        const QString arc = archiveInDir(QStringLiteral("prefix.") + fmt);
        const Result cr = create(fmt, arc, items);
        QVERIFY2(cr.ok(), qPrintable(cr.message + cr.details));
        QVERIFY(QDir(tmp.path()).entryList({ ".qa-*" }, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
        const QString out = dir(QStringLiteral("pfx-out-") + fmt);
        QVERIFY(extract(arc, out).ok());
        QCOMPARE(readFile(out + "/a/b/hello.txt"), readFile(src + "/hello.txt"));
        QCOMPARE(readFile(out + "/hello.txt"), QByteArray("other hello"));
        QCOMPARE(readFile(out + "/x/docs-copy/nested/notes.txt"), readFile(src + "/docs/nested/notes.txt"));
        QCOMPARE(readFile(out + "/with space.txt"), readFile(src + "/with space.txt"));
    }

    void volumes_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::newRow("7z") << "7z";
        QTest::newRow("zip") << "zip";
        QTest::newRow("tar") << "tar";
        QTest::newRow("wim") << "wim";
    }
    void volumes()
    {
        QFETCH(QString, fmt);
        const QString big = dir(QStringLiteral("volsrc-") + fmt);
        QByteArray rnd(1500 * 1024, 0);
        QRandomGenerator g(5);
        for (char &c : rnd) c = char(g.bounded(256));
        writeFile(big + "/random.bin", rnd);
        const QString arc = archiveInDir(QStringLiteral("vol.%1").arg(fmt));
        CompressionOptions o; o.volumeSize = 500 * 1000;
        const Result cr = create(fmt, arc, { { big + "/random.bin", "random.bin" } }, o);
        QVERIFY2(cr.ok(), qPrintable(cr.message + cr.details));
        QVERIFY(!QFileInfo::exists(arc));
        QVERIFY(QFileInfo::exists(arc + ".001") && QFileInfo::exists(arc + ".002") && QFileInfo::exists(arc + ".003"));
        QVERIFY(QDir(tmp.path()).entryList({ ".qa-*" }, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
        ArchiveListing l;
        QVERIFY(list(arc + ".001", {}, l).ok());
        QVERIFY(l.info.multiVolume);
        QVERIFY(l.info.volumes.size() >= 3);
        QVERIFY(find(l, QStringLiteral("random.bin")));
        const QString out = dir(QStringLiteral("volout-") + fmt);
        QVERIFY(extract(arc + ".001", out).ok());
        QCOMPARE(readFile(out + "/random.bin"), rnd);
        // modification of volumes is refused
        UpdateRequest u; u.deletes = { "random.bin" };
        QCOMPARE(update(arc + ".001", u).status, Status::Unsupported);
    }

    void update_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::addColumn<QString>("pw");
        QTest::addColumn<bool>("hdr");
        QTest::newRow("7z") << "7z" << "" << false;
        QTest::newRow("zip") << "zip" << "" << false;
        QTest::newRow("tar") << "tar" << "" << false;
        QTest::newRow("wim") << "wim" << "" << false;
        QTest::newRow("7z-encrypted-headers") << "7z" << "pw!" << true;
        QTest::newRow("zip-aes") << "zip" << "pw!" << false;
    }
    void update()
    {
        QFETCH(QString, fmt);
        QFETCH(QString, pw);
        QFETCH(bool, hdr);
        const QString arc = archiveInDir(QStringLiteral("upd-%1-%2.%3").arg(pw.isEmpty() ? "p" : "e").arg(int(hdr)).arg(fmt));
        CompressionOptions o; o.password = pw; o.encryptHeaders = hdr;
        QVERIFY(create(fmt, arc, topItems(src), o).ok());

        // delete: folder subtree + a file
        UpdateRequest d; d.deletes = { "docs/nested/deep", "hello.txt" };
        const Result dr = update(arc, d, pw);
        QVERIFY2(dr.ok(), qPrintable(dr.message + dr.details));
        ArchiveListing l;
        QVERIFY(list(arc, pw, l).ok());
        QVERIFY(!find(l, "hello.txt") && !find(l, "docs/nested/deep") && !find(l, "docs/nested/deep/data.bin"));
        QVERIFY(find(l, "docs/nested/notes.txt") && find(l, "docs/readme.md"));

        // rename a file and a folder (descendants move too)
        UpdateRequest r; r.renames = { { "with space.txt", "renamed ✓ file.txt" }, { "docs", "documents" } };
        const Result rr = update(arc, r, pw);
        QVERIFY2(rr.ok(), qPrintable(rr.message + rr.details));
        QVERIFY(list(arc, pw, l).ok());
        QVERIFY(find(l, "renamed ✓ file.txt") && !find(l, "with space.txt"));
        QVERIFY(find(l, "documents/nested/notes.txt") && find(l, "documents/readme.md") && find(l, "documents/nested"));
        QVERIFY(!find(l, "docs") && !find(l, "docs/readme.md"));
        // renaming onto an existing name is refused, missing source is NotFound
        UpdateRequest bad; bad.renames = { { "script.sh", "documents" } };
        QCOMPARE(update(arc, bad, pw).status, Status::Failed);
        bad.renames = { { "nope", "x" } };
        QCOMPARE(update(arc, bad, pw).status, Status::NotFound);

        // new folders + adds (replace script.sh, new file with prefix)
        const QString addDir = dir(QStringLiteral("add-%1-%2-%3").arg(fmt).arg(int(hdr)).arg(pw.isEmpty()));
        writeFile(addDir + "/script.sh", "#!/bin/sh\necho replaced\n");
        writeFile(addDir + "/extra ünï.txt", "extra");
        UpdateRequest a;
        a.newFolders = { "fresh/inner", "documents/newdir" };
        a.adds = { { addDir + "/script.sh", "script.sh" }, { addDir + "/extra ünï.txt", "documents/extra ünï.txt" } };
        const Result ar = update(arc, a, pw);
        QVERIFY2(ar.ok(), qPrintable(ar.message + ar.details));
        QVERIFY(list(arc, pw, l).ok());
        QVERIFY(find(l, "fresh/inner") && find(l, "fresh/inner")->isDir);
        QVERIFY(find(l, "documents/newdir") && find(l, "documents/newdir")->isDir);
        QVERIFY(find(l, "documents/extra ünï.txt") && find(l, "script.sh"));
        QVERIFY(find(l, "documents/readme.md"));
        if (!pw.isEmpty()) {
            QVERIFY(find(l, "documents/extra ünï.txt")->encrypted);
            QVERIFY(find(l, "documents/readme.md")->encrypted);
            ArchiveListing nl;
            const Status st = list(arc, {}, nl).status;
            QCOMPARE(st, hdr ? Status::PasswordRequired : Status::Ok);
            QCOMPARE(update(arc, a, {}).status, Status::PasswordRequired);
        }
        const QString out = dir(QStringLiteral("updout-%1-%2-%3").arg(fmt).arg(int(hdr)).arg(pw.isEmpty()));
        QVERIFY(extract(arc, out, pw).ok());
        QCOMPARE(readFile(out + "/script.sh"), QByteArray("#!/bin/sh\necho replaced\n"));
        QCOMPARE(readFile(out + "/documents/extra ünï.txt"), QByteArray("extra"));
        QCOMPARE(readFile(out + "/documents/nested/notes.txt"), readFile(src + "/docs/nested/notes.txt"));
        QVERIFY(QFileInfo(out + "/fresh/inner").isDir());
        QVERIFY(!QFileInfo::exists(out + "/hello.txt"));
        QVERIFY(QDir(tmp.path()).entryList({ ".qa-*" }, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
        OperationContext ctx;
        QVERIFY(e->test({ arc, {} }, pw, ctx).ok());
    }

};

QTEST_GUILESS_MAIN(TestSevenZipEngine)
#include "tst_engine_7zip.moc"
