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

class TestSevenZipEngineMore : public QObject {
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

    void updateUnsupported()
    {
        const QString gz = archiveInDir(QStringLiteral("u.txt.gz"));
        QVERIFY(create(QStringLiteral("gz"), gz, { { src + "/hello.txt", "hello.txt" } }).ok());
        UpdateRequest u; u.deletes = { "hello.txt" };
        QCOMPARE(update(gz, u).status, Status::Unsupported);
        QCOMPARE(update(archiveInDir(QStringLiteral("missing.7z")), u).status, Status::NotFound);
    }

    void externalTools_data()
    {
        QTest::addColumn<QString>("fmt");
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QStringList>("args");   // %A = archive, run inside the source tree
        QTest::newRow("tar-pax") << "tar" << "bsdtar" << QStringList { "--format", "pax", "-cf", "%A", "." };
        QTest::newRow("tar-gnu") << "tar" << "bsdtar" << QStringList { "--format", "gnutar", "-cf", "%A", "." };
        QTest::newRow("cpio") << "cpio" << "bsdtar" << QStringList { "--format", "newc", "-cf", "%A", "." };
        QTest::newRow("iso") << "iso" << "bsdtar" << QStringList { "--format", "iso9660", "-cf", "%A", "." };
        QTest::newRow("7z-bsdtar") << "7z" << "bsdtar" << QStringList { "--format", "7zip", "-cf", "%A", "." };
        QTest::newRow("zip-bsdtar") << "zip" << "bsdtar" << QStringList { "--format", "zip", "-cf", "%A", "." };
        QTest::newRow("ar") << "ar" << "bsdtar" << QStringList { "--format", "ar", "-cf", "%A", "hello.txt", "with space.txt", "script.sh" };
        QTest::newRow("squashfs") << "squashfs" << "mksquashfs" << QStringList { ".", "%A", "-noappend", "-quiet" };
        QTest::newRow("cab") << "cab" << "gcab" << QStringList { "-c", "-n", "%A", "hello.txt", "with space.txt", "script.sh" };
        QTest::newRow("lha") << "lha" << "lha" << QStringList { "c", "%A", "hello.txt", "with space.txt", "script.sh" };
        QTest::newRow("arj") << "arj" << "arj" << QStringList { "a", "-y", "%A", "hello.txt", "with space.txt", "script.sh" };
        QTest::newRow("gz") << "gz" << "gzip" << QStringList { "-k", "-c", "hello.txt", ">%A" };
        QTest::newRow("xz") << "xz" << "xz" << QStringList { "-k", "-c", "hello.txt", ">%A" };
        QTest::newRow("bz2") << "bz2" << "bzip2" << QStringList { "-k", "-c", "hello.txt", ">%A" };
        QTest::newRow("zst") << "zst" << "zstd" << QStringList { "-q", "-c", "hello.txt", ">%A" };
    }
    void externalTools()
    {
        QFETCH(QString, fmt);
        QFETCH(QString, tool);
        QFETCH(QStringList, args);
        const QString exe = qa::test::tool(tool);
        if (exe.isEmpty())
            QSKIP(qPrintable(tool + " not installed"));
        if (e->capabilities(fmt) == Capability::None)
            QSKIP("format not supported by this 7-Zip build");
        const QString arc = archiveInDir(QStringLiteral("ext-%1-%2.%1").arg(fmt, tool));
        QFile::remove(arc);
        QStringList a;
        QString redirect;
        for (QString s : args) {
            if (s.startsWith('>')) redirect = s.mid(1).replace("%A", arc);
            else a << s.replace("%A", arc);
        }
        if (redirect.isEmpty()) {
            QVERIFY2(sh(exe, a, src), "fixture tool failed");
        } else {
            QProcess p; p.setWorkingDirectory(src); p.setStandardOutputFile(redirect);
            p.start(exe, a); QVERIFY(p.waitForFinished(30000) && p.exitCode() == 0);
        }
        ArchiveListing l;
        const Result lr = list(arc, {}, l, fmt);
        QVERIFY2(lr.ok(), qPrintable(lr.message + lr.details));
        QVERIFY(!l.entries.isEmpty());
        const QString out = dir(QStringLiteral("extout-%1-%2").arg(fmt, tool));
        const Result xr = extract(arc, out);
        QVERIFY2(xr.ok(), qPrintable(xr.message + xr.details));
        OperationContext ctx;
        QVERIFY2(e->test({ arc, fmt }, {}, ctx).ok(), "test()");
        if (fmt == QLatin1String("gz") || fmt == QLatin1String("xz") || fmt == QLatin1String("bz2") || fmt == QLatin1String("zst")) {
            QCOMPARE(readFile(out + "/" + l.entries.first().path), readFile(src + "/hello.txt"));
            return;
        }
        QCOMPARE(readFile(out + "/hello.txt"), readFile(src + "/hello.txt"));
        QCOMPARE(readFile(out + "/with space.txt"), readFile(src + "/with space.txt"));
        if (fmt == QLatin1String("tar") || fmt == QLatin1String("7z") || fmt == QLatin1String("zip")
            || fmt == QLatin1String("cpio") || fmt == QLatin1String("iso") || fmt == QLatin1String("squashfs")) {
            QCOMPARE(readFile(out + "/docs/nested/notes.txt"), readFile(src + "/docs/nested/notes.txt"));
            QVERIFY(find(l, "docs") && find(l, "docs")->isDir);
        }
        if (fmt == QLatin1String("tar") || fmt == QLatin1String("squashfs") || fmt == QLatin1String("cpio")) {
            const ArchiveEntry *ln = find(l, "link-to-hello");
            QVERIFY(ln && ln->isSymlink);
            QVERIFY(QFileInfo(out + "/link-to-hello").isSymLink());
            if (fmt == QLatin1String("tar"))
                QCOMPARE(ln->linkTarget, QStringLiteral("hello.txt"));
        }
    }

    void rarWithoutCodecIsUnsupported()
    {
        const EngineStatus s = e->probe();
        const QString fake = archiveInDir(QStringLiteral("fake.rar"));
        writeFile(fake, QByteArray("Rar!\x1a\x07\x01\x00", 8) + QByteArray(64, 'x'));
        ExtractRequest r; r.archive = { fake, "rar" }; r.destination = dir(QStringLiteral("rar-out"));
        OperationContext ctx;
        if (!s.notes.isEmpty()) {     // no RAR codec
            QCOMPARE(e->extract(r, ctx).status, Status::Unsupported);
            QCOMPARE(e->test(r.archive, {}, ctx).status, Status::Unsupported);
            QVERIFY(!e->capabilities(QStringLiteral("rar")).testFlag(Capability::Extract));
        } else {
            QVERIFY(e->capabilities(QStringLiteral("rar")).testFlag(Capability::Extract));
        }
        // a truncated fake is never reported as success
        ArchiveListing l;
        QVERIFY(!list(fake, {}, l, "rar").ok());
    }

    void errors()
    {
        ArchiveListing l;
        QCOMPARE(list(archiveInDir(QStringLiteral("absent.7z")), {}, l).status, Status::NotFound);
        const QString junk = archiveInDir(QStringLiteral("junk.zip"));
        writeFile(junk, QByteArray(5000, 'j'));
        QCOMPARE(list(junk, {}, l).status, Status::Unsupported);
        QCOMPARE(extract(junk, dir(QStringLiteral("junk-out"))).status, Status::Unsupported);
        // corrupt data: flip bytes in the middle of a stored zip
        const QString arc = archiveInDir(QStringLiteral("corrupt.zip"));
        CompressionOptions o; o.level = 0;
        QVERIFY(create(QStringLiteral("zip"), arc, { { src + "/docs", "docs" } }, o).ok());
        QByteArray data = readFile(arc);
        const qsizetype at = data.indexOf(QByteArray(100, 'x'));
        QVERIFY(at > 0);
        data[at + 10] = 'Q';
        writeFile(arc, data);
        OperationContext ctx;
        const Result t = e->test({ arc, {} }, {}, ctx);
        QCOMPARE(t.status, Status::Corrupt);
        QVERIFY(!t.details.isEmpty());
        QCOMPARE(extract(arc, dir(QStringLiteral("corrupt-out"))).status, Status::Corrupt);
    }

    void progressReporting()
    {
        const QString arc = archiveInDir(QStringLiteral("prog.7z"));
        const QString bigSrc = dir(QStringLiteral("prog-src"));
        TreeOptions to; to.largeFile = true;
        makeSampleTree(bigSrc, to);
        QVERIFY(create(QStringLiteral("7z"), arc, topItems(bigSrc)).ok());
        ExtractRequest r; r.archive = { arc, {} }; r.destination = dir(QStringLiteral("prog-out"));
        OperationContext ctx;
        QSet<QString> items;
        double maxFraction = -1;
        ctx.setObserver([&] { items.insert(ctx.currentItem()); maxFraction = qMax(maxFraction, ctx.fraction()); });
        QVERIFY(e->extract(r, ctx).ok());
        QCOMPARE(ctx.phase(), QStringLiteral("Extracting"));
        QVERIFY2(items.contains("big.bin") || items.contains("hello.txt"), qPrintable(items.values().join(',')));
        QVERIFY(maxFraction > 0.5);
    }

    void cancelCreate()
    {
        const QString bigSrc = dir(QStringLiteral("cancel-src"));
        QByteArray rnd(48 * 1024 * 1024, 0);
        QRandomGenerator g(9);
        for (qsizetype i = 0; i < rnd.size(); i += 4)
            *reinterpret_cast<quint32 *>(rnd.data() + i) = g.generate();
        writeFile(bigSrc + "/huge.bin", rnd);
        const QString arc = archiveInDir(QStringLiteral("cancel.7z"));
        OperationContext ctx;
        QTimer::singleShot(400, [&] { ctx.cancel(); });
        CreateRequest r; r.archivePath = arc; r.formatId = "7z"; r.items = { { bigSrc + "/huge.bin", "huge.bin" } };
        r.options.level = 9; r.options.threads = 1;
        QElapsedTimer t; t.start();
        auto fut = QtConcurrent::run([&] { return e->create(r, ctx); });
        while (!fut.isFinished()) { QTest::qWait(20); }
        QCOMPARE(fut.result().status, Status::Cancelled);
        QVERIFY(t.elapsed() < 8000);
        QVERIFY(!QFileInfo::exists(arc));
        QVERIFY(QDir(tmp.path()).entryList({ ".qa-*" }, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
        // pre-cancelled contexts return immediately
        OperationContext pre; pre.cancel();
        r.archivePath = archiveInDir(QStringLiteral("pre.7z"));
        QCOMPARE(e->create(r, pre).status, Status::Cancelled);
        QVERIFY(!QFileInfo::exists(r.archivePath));
        // cancelled update leaves the archive intact
        const QString good = archiveInDir(QStringLiteral("keep.7z"));
        QVERIFY(create(QStringLiteral("7z"), good, topItems(src)).ok());
        const QByteArray before = readFile(good);
        UpdateRequest u; u.archive = { good, {} }; u.deletes = { "hello.txt" };
        QCOMPARE(e->update(u, pre).status, Status::Cancelled);
        QCOMPARE(readFile(good), before);
        ExtractRequest xr; xr.archive = { good, {} }; xr.destination = dir(QStringLiteral("cancel-x"));
        QCOMPARE(e->extract(xr, pre).status, Status::Cancelled);
    }
};

QTEST_GUILESS_MAIN(TestSevenZipEngineMore)
#include "tst_engine_7zip_more.moc"
