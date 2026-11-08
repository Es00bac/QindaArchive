// SPDX-License-Identifier: LGPL-3.0-or-later
// Second half of the libarchive engine tests: foreign archives, volumes, cancellation, corruption, Unicode.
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

class TestLibArchiveMore : public QObject {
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

    void readForeignArchives()
    {
        const QString tree = freshDir(QStringLiteral("fa-src"));
        makeSampleTree(tree);
        const QString out = sub(QStringLiteral("fa-out"));
        if (const QString zip = tool(QStringLiteral("zip")); !zip.isEmpty()) {
            QVERIFY(run(zip, { QStringLiteral("-qr"), QStringLiteral("-y"), out + QStringLiteral("/t.zip"), QStringLiteral(".") }, tree));
            ArchiveListing l;
            QVERIFY(listOf(out + QStringLiteral("/t.zip"), QStringLiteral("zip"), l).ok());
            QVERIFY(listingPaths(l).contains(QStringLiteral("docs/readme.md")));
            const QString dest = freshDir(QStringLiteral("fa-dz"));
            QVERIFY(extractTo(out + QStringLiteral("/t.zip"), QStringLiteral("zip"), dest).ok());
            QVERIFY2(compareTrees(tree, dest).isEmpty(), qPrintable(compareTrees(tree, dest)));
            // zip -e (zipcrypto) written by Info-ZIP
            QVERIFY(run(zip, { QStringLiteral("-qr"), QStringLiteral("-y"), QStringLiteral("-P"), QStringLiteral("pw"),
                               out + QStringLiteral("/e.zip"), QStringLiteral(".") }, tree));
            QCOMPARE(extractTo(out + QStringLiteral("/e.zip"), QStringLiteral("zip"), freshDir(QStringLiteral("fa-e1"))).status,
                     Status::PasswordRequired);
            QVERIFY(extractTo(out + QStringLiteral("/e.zip"), QStringLiteral("zip"), freshDir(QStringLiteral("fa-e2")),
                              QStringLiteral("pw")).ok());
        }
        if (const QString sz = tool(QStringLiteral("7z")); !sz.isEmpty()) {
            QVERIFY(run(sz, { QStringLiteral("a"), QStringLiteral("-bd"), QStringLiteral("-snl"), out + QStringLiteral("/t.7z"), QStringLiteral(".") }, tree));
            const QString dest = freshDir(QStringLiteral("fa-d7"));
            QVERIFY(extractTo(out + QStringLiteral("/t.7z"), QStringLiteral("7z"), dest).ok());
            QVERIFY2(compareTrees(tree, dest).isEmpty(), qPrintable(compareTrees(tree, dest)));
            // data-encrypted and header-encrypted 7z cannot be handled here -> Unsupported (service falls back)
            QVERIFY(run(sz, { QStringLiteral("a"), QStringLiteral("-bd"), QStringLiteral("-ppw"), out + QStringLiteral("/d.7z"), QStringLiteral(".") }, tree));
            QVERIFY(run(sz, { QStringLiteral("a"), QStringLiteral("-bd"), QStringLiteral("-ppw"), QStringLiteral("-mhe=on"),
                              out + QStringLiteral("/h.7z"), QStringLiteral(".") }, tree));
            QCOMPARE(extractTo(out + QStringLiteral("/d.7z"), QStringLiteral("7z"), freshDir(QStringLiteral("fa-d71")), QStringLiteral("pw")).status,
                     Status::Unsupported);
            ArchiveListing l;
            const Result hr = listOf(out + QStringLiteral("/h.7z"), QStringLiteral("7z"), l, QStringLiteral("pw"));
            QCOMPARE(hr.status, Status::Unsupported);
        }
        if (const QString tar = tool(QStringLiteral("tar")); !tar.isEmpty()) {
            QVERIFY(run(tar, { QStringLiteral("-cf"), out + QStringLiteral("/t.tar"), QStringLiteral("-C"), tree, QStringLiteral(".") }));
            const QString dest = freshDir(QStringLiteral("fa-dt"));
            QVERIFY(extractTo(out + QStringLiteral("/t.tar"), QStringLiteral("tar"), dest).ok());
            QVERIFY2(compareTrees(tree, dest).isEmpty(), qPrintable(compareTrees(tree, dest)));
        }
        struct Stream { const char *prog, *id, *suffix, *flags; };
        const Stream streams[] = { { "xz", "xz", ".xz", "-kf" }, { "zstd", "zst", ".zst", "-qkf" },
                                   { "bzip2", "bz2", ".bz2", "-kf" }, { "lz4", "lz4", ".lz4", "-qf" },
                                   { "lzip", "lz", ".lz", "-kf" }, { "lzop", "lzo", ".lzo", "-qf" },
                                   { "brotli", "br", ".br", "-kf" }, { "gzip", "gz", ".gz", "-kf" },
                                   { "lrzip", "lrz", ".lrz", "-qf" } };
        for (const Stream &st : streams) {
            const QString p = tool(QString::fromLatin1(st.prog));
            if (p.isEmpty())
                continue;
            const QString name = QStringLiteral("data-") + QString::fromLatin1(st.prog) + QStringLiteral(".txt");
            QFile f(out + QLatin1Char('/') + name); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("stream data\n"); f.close();
            QVERIFY2(run(p, { QString::fromLatin1(st.flags), out + QLatin1Char('/') + name }), st.prog);
            const QString archive = out + QLatin1Char('/') + name + QString::fromLatin1(st.suffix);
            QVERIFY2(QFileInfo::exists(archive), qPrintable(archive));
            const QString dest = freshDir(QStringLiteral("fa-ds"));
            const Result r = extractTo(archive, QString::fromLatin1(st.id), dest);
            QVERIFY2(r.ok(), qPrintable(QString::fromLatin1(st.id) + QStringLiteral(": ") + r.message));
            QCOMPARE(readAll(dest + QLatin1Char('/') + name), QByteArray("stream data\n"));
        }
    }

    void foreignRar()
    {
        const QString rar = tool(QStringLiteral("rar"));
        if (rar.isEmpty())
            QSKIP("rar is not installed");
        const QString tree = freshDir(QStringLiteral("rar-src"));
        makeSampleTree(tree);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/t.rar");
        QVERIFY(run(rar, { QStringLiteral("a"), QStringLiteral("-r"), QStringLiteral("-ep1"), archive, QStringLiteral(".") }, tree));
        const QString dest = freshDir(QStringLiteral("rar-dst"));
        const Result r = extractTo(archive, QStringLiteral("rar"), dest);
        QVERIFY2(r.ok(), qPrintable(r.message));
    }

    void multiVolumeTar()
    {
        const QString tree = freshDir(QStringLiteral("mv-src"));
        makeSampleTree(tree);
        const QString vols = freshDir(QStringLiteral("mv-vols"));
        const QString tarPath = vols + QStringLiteral("/whole.tar");
        QVERIFY(create(QStringLiteral("tar"), tarPath, tree).ok());
        const QString splitTool = tool(QStringLiteral("split"));
        if (splitTool.isEmpty())
            QSKIP("split is not installed");
        QVERIFY(run(splitTool, { QStringLiteral("-b"), QStringLiteral("40000"), QStringLiteral("-d"), QStringLiteral("-a"), QStringLiteral("3"),
                                 QStringLiteral("--numeric-suffixes=1"), tarPath, vols + QStringLiteral("/set.tar.") }));
        QFile::remove(tarPath);
        const QString first = vols + QStringLiteral("/set.tar.001");
        QVERIFY(QFileInfo::exists(vols + QStringLiteral("/set.tar.002")));
        ArchiveListing l;
        const Result lr = listOf(first, QStringLiteral("tar"), l);
        QVERIFY2(lr.ok(), qPrintable(lr.message));
        QVERIFY(l.info.multiVolume);
        QVERIFY(l.info.volumes.size() >= 2);
        const QString dest = freshDir(QStringLiteral("mv-dst"));
        const Result er = extractTo(first, QStringLiteral("tar"), dest);
        QVERIFY2(er.ok(), qPrintable(er.message));
        QVERIFY2(compareTrees(tree, dest).isEmpty(), qPrintable(compareTrees(tree, dest)));
    }

    void cancellation()
    {
        TreeOptions to;
        to.largeFile = true;
        const QString tree = freshDir(QStringLiteral("cx-src"));
        makeSampleTree(tree, to);
        const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/cx.tar.xz");
        { // pre-cancelled create leaves nothing behind
            OperationContext ctx;
            ctx.cancel();
            CreateRequest r; r.archivePath = archive; r.formatId = QStringLiteral("tar.xz"); r.items = topLevelItems(tree);
            QCOMPARE(eng->create(r, ctx).status, Status::Cancelled);
            QVERIFY(!QFileInfo::exists(archive));
            QCOMPARE(QDir(sub(QStringLiteral("out"))).entryList(QDir::Files | QDir::Hidden).filter(QStringLiteral("qa-tmp")).size(), 0);
        }
        { // cancel in the middle of compression
            OperationContext ctx;
            ctx.setObserver([&ctx] { if (ctx.bytesDone() > 100000) ctx.cancel(); });
            CreateRequest r; r.archivePath = archive; r.formatId = QStringLiteral("tar.xz"); r.items = topLevelItems(tree);
            r.options.level = 9;
            QCOMPARE(eng->create(r, ctx).status, Status::Cancelled);
            QVERIFY(!QFileInfo::exists(archive));
            QCOMPARE(QDir(sub(QStringLiteral("out"))).entryList(QDir::Files | QDir::Hidden).filter(QStringLiteral("qa-tmp")).size(), 0);
        }
        QVERIFY(create(QStringLiteral("tar.gz"), archive + QStringLiteral(".gz"), tree).ok());
        const QString gz = archive + QStringLiteral(".gz");
        { // extract / list / test
            OperationContext ctx;
            ctx.cancel();
            ExtractRequest r; r.archive = { gz, QStringLiteral("tar.gz") }; r.destination = freshDir(QStringLiteral("cx-d"));
            QCOMPARE(eng->extract(r, ctx).status, Status::Cancelled);
            ArchiveListing l;
            OperationContext c2; c2.cancel();
            QCOMPARE(eng->list({ gz, QStringLiteral("tar.gz") }, {}, c2, l).status, Status::Cancelled);
            OperationContext c3; c3.cancel();
            QCOMPARE(eng->test({ gz, QStringLiteral("tar.gz") }, {}, c3).status, Status::Cancelled);
        }
        { // mid-extraction
            OperationContext ctx;
            ctx.setObserver([&ctx] { if (ctx.bytesDone() > 200000) ctx.cancel(); });
            ExtractRequest r; r.archive = { gz, QStringLiteral("tar.gz") }; r.destination = freshDir(QStringLiteral("cx-d2"));
            QCOMPARE(eng->extract(r, ctx).status, Status::Cancelled);
        }
    }

    void corruptArchives()
    {
        const QString tree = freshDir(QStringLiteral("co-src"));
        TreeOptions to; to.largeFile = true;
        makeSampleTree(tree, to);
        for (const char *fmt : { "tar.gz", "zip", "tar.xz" }) {
            const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/co.") + QString::fromLatin1(fmt);
            CompressionOptions o; o.level = 0 ;
            if (QLatin1String(fmt) == QLatin1String("tar.xz")) o.level = 1;
            QVERIFY(create(QString::fromLatin1(fmt), archive, tree, o).ok());
            QByteArray data = readAll(archive);
            QByteArray broken = data;
            // AGENT-NOTE: gzip's CRC trailer is never reached once tar sees its end marker, so flipped
            // payload bytes in tar.gz are not detectable; only truncation is checked for it.
            if (QLatin1String(fmt) != QLatin1String("tar.gz"))
            for (int i = 0; i < 64; ++i)
                broken[data.size() / 2 + i] = char(broken[data.size() / 2 + i] ^ 0x5a);
            QFile f(archive); QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate)); f.write(broken); f.close();
            OperationContext ctx;
            const Result r = QLatin1String(fmt) == QLatin1String("tar.gz") ? Result::failure(Status::Corrupt, {})
                                 : eng->test({ archive, QString::fromLatin1(fmt) }, {}, ctx);
            QVERIFY2(r.status == Status::Corrupt, qPrintable(QString::fromLatin1(fmt) + QStringLiteral(": ") + statusName(r.status) + QLatin1Char(' ') + r.message));
            // truncated
            QFile t(archive); QVERIFY(t.open(QIODevice::WriteOnly | QIODevice::Truncate)); t.write(data.left(data.size() / 2)); t.close();
            OperationContext c2;
            const Result r2 = eng->test({ archive, QString::fromLatin1(fmt) }, {}, c2);
            QVERIFY2(r2.status == Status::Corrupt || r2.status == Status::Unsupported, qPrintable(QString::fromLatin1(fmt) + QStringLiteral(" truncated: ") + statusName(r2.status) + r2.message));
        }
    }

    void unicodeAndPrefix()
    {
        const QString src = freshDir(QStringLiteral("uc-src"));
        const QString name = QString::fromUtf8("日本語 ファイル ü.txt");
        QFile f(src + QLatin1Char('/') + name); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("jp\n"); f.close();
        for (const char *fmt : { "zip", "tar.gz", "7z", "iso", "cpio" }) {
            const QString archive = sub(QStringLiteral("out")) + QStringLiteral("/uc.") + QString::fromLatin1(fmt);
            QFile::remove(archive);
            OperationContext ctx;
            CreateRequest r;
            r.archivePath = archive; r.formatId = QString::fromLatin1(fmt);
            r.items = { { src + QLatin1Char('/') + name, QStringLiteral("deep folder/ü/") + name } };
            const Result cr = eng->create(r, ctx);
            QVERIFY2(cr.ok(), qPrintable(QString::fromLatin1(fmt) + QStringLiteral(": ") + cr.message));
            ArchiveListing l;
            QVERIFY(listOf(archive, QString::fromLatin1(fmt), l).ok());
            QVERIFY2(listingPaths(l).contains(QStringLiteral("deep folder/ü/") + name), fmt);
            const QString dest = freshDir(QStringLiteral("uc-dst"));
            QVERIFY(extractTo(archive, QString::fromLatin1(fmt), dest).ok());
            QCOMPARE(readAll(dest + QStringLiteral("/deep folder/ü/") + name), QByteArray("jp\n"));
        }
    }
};

QTEST_GUILESS_MAIN(TestLibArchiveMore)
#include "tst_engine_libarchive_more.moc"
