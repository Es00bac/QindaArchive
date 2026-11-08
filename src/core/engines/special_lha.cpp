// SPDX-License-Identifier: LGPL-3.0-or-later
// LHa (LZH) engine on /usr/bin/lha (LHa for UNIX 1.14i).
//
// AGENT-NOTE: lha 1.14i needs `--system-kanji-code=utf8 --archive-kanji-code=<x>`
// AFTER the command word, otherwise it prints "iconv() failure" for non-ASCII
// names. Names in modern archives are UTF-8; archives written by Japanese DOS/
// Windows tools use Shift-JIS. We list with utf8 first and fall back to sjis
// when lha reports an iconv failure, then use the same code for extraction.
// AGENT-NOTE: `lha d` deletes only the exact names given; directory entries
// are stored as "dir/" and must be passed with the trailing slash, and a
// folder does NOT take its children with it, so deletes are expanded from the
// listing. `lha x` needs the "dir/" spelling to create empty folders.
// AGENT-NOTE: lha has no wildcard-off switch; names containing * ? [ may
// match more than intended (extraction/delete by name).
// AGENT-NOTE: stdin is closed and `f` (force) is always passed so lha never
// asks about overwriting.
#include "special_common.h"
#include "special_parsers.h"
#include <QFileInfo>

namespace qa::special {
namespace {

const QString kFormat = QStringLiteral("lha");

QDateTime parseLhaTime(const QString &mon, const QString &day, const QString &timeOrYear)
{
    static const QStringList months = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const int m = months.indexOf(mon) + 1;
    if (m == 0)
        return {};
    const QDate today = QDate::currentDate();
    if (timeOrYear.contains(QLatin1Char(':'))) {
        // No year printed: the entry is less than ~6 months old.
        const QTime t = QTime::fromString(timeOrYear, QStringLiteral("H:mm"));
        QDate d(today.year(), m, day.toInt());
        if (d.isValid() && d > today.addDays(1))
            d = d.addYears(-1);
        return d.isValid() ? QDateTime(d, t) : QDateTime();
    }
    const QDate d(timeOrYear.toInt(), m, day.toInt());
    return d.isValid() ? QDateTime(d, QTime(0, 0)) : QDateTime();
}

quint32 modeFromString(const QString &s)
{
    if (s.size() < 10)
        return 0;
    quint32 mode = 0;
    const char *bits = "rwxrwxrwx";
    for (int i = 0; i < 9; ++i) {
        const QChar c = s.at(i + 1);
        if (c != QLatin1Char('-'))
            mode |= 1u << (8 - i);
        Q_UNUSED(bits)
    }
    if (s.at(3) == QLatin1Char('s') || s.at(3) == QLatin1Char('S')) mode |= 04000;
    if (s.at(6) == QLatin1Char('s') || s.at(6) == QLatin1Char('S')) mode |= 02000;
    if (s.at(9) == QLatin1Char('t') || s.at(9) == QLatin1Char('T')) mode |= 01000;
    switch (s.at(0).toLatin1()) {
    case 'd': mode |= 0040000; break;
    case 'l': mode |= 0120000; break;
    default: mode |= 0100000; break;
    }
    return mode;
}

QStringList kanjiArgs(const QString &archiveCode)
{
    return { QStringLiteral("--system-kanji-code=utf8"), QStringLiteral("--archive-kanji-code=") + archiveCode };
}

struct LhaList {
    Result result;
    QList<ArchiveEntry> entries;
    QString charset = QStringLiteral("utf8");
    ProcessResult pr;
};

class LhaEngine : public Engine {
public:
    QString id() const override { return QStringLiteral("lha"); }
    QString displayName() const override { return QStringLiteral("LHa (lha)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString p = programPath(QStringLiteral("lha"));
            s.available = !p.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install app-arch/lha");
                return;
            }
            s.programs = { p };
            s.version = probeVersion(p, { QStringLiteral("--version") }, QStringLiteral("version\\s+(\\S+)"));
            s.notes = QStringLiteral("No passwords, no renames. Names are read as UTF-8 (Shift-JIS archives are detected). "
                                     "Symlinks are stored as links.");
        });
        return m_probe.status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        if (formatId != kFormat || !probe().available)
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test | Capability::Create | Capability::Add
            | Capability::Delete;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx, ArchiveListing &out) override
    {
        Q_UNUSED(password)
        const QString prog = programPath(QStringLiteral("lha"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("lha"), QStringLiteral("app-arch/lha"));
        LhaList l = listWithCharset(prog, archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        out.entries = l.entries;
        out.info.formatId = kFormat;
        out.info.formatName = QStringLiteral("LHa / LZH");
        out.info.engineId = id();
        out.info.physicalSize = QFileInfo(archive.path).size();
        out.info.extra.insert(QStringLiteral("nameEncoding"), l.charset);
        QStringList methods;
        for (const ArchiveEntry &e : l.entries)
            if (!e.isDir && !e.method.isEmpty() && !methods.contains(e.method))
                methods << e.method;
        out.info.method = methods.join(QLatin1Char(' '));
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("lha"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("lha"), QStringLiteral("app-arch/lha"));
        ctx.setPhase(QStringLiteral("Reading"));
        LhaList l = listWithCharset(prog, req.archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        qint64 total = 0;
        for (const ArchiveEntry &e : l.entries)
            ++total;
        QStringList patterns;
        for (const QString &e : req.entries) {
            patterns << e << e + QLatin1Char('/');
        }
        ctx.setPhase(QStringLiteral("Extracting"));
        qint64 done = 0;
        auto onLine = [&](const QString &line, bool) {
            const int tab = line.indexOf(QStringLiteral("\t- "));
            if (tab > 0) {
                ctx.setCurrentItem(line.left(tab));
                if (line.contains(QStringLiteral("Melted")) && total > 0)
                    ctx.setFraction(double(++done) / double(total));
            }
        };
        const QList<QStringList> groups = patterns.isEmpty() ? QList<QStringList> { {} } : chunked(patterns, 1000);
        for (const QStringList &group : groups) {
            ProcessSpec spec;
            spec.program = prog;
            spec.args = { QStringLiteral("xfw=") + req.destination };
            spec.args += kanjiArgs(l.charset);
            spec.args << req.archive.path << group;
            spec.onLine = onLine;
            const ProcessResult pr = runProcess(spec, ctx);
            Result r = processProblem(pr, QStringLiteral("lha"));
            if (!r.ok())
                return r;
            if (pr.exitCode != 0 || pr.stderrData.contains("CRC error") || pr.stderrData.contains("Error"))
                return classify(pr, QStringLiteral("Extraction failed."));
        }
        ctx.setFraction(1.0);
        return Result::success();
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        Q_UNUSED(password)
        const QString prog = programPath(QStringLiteral("lha"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("lha"), QStringLiteral("app-arch/lha"));
        ctx.setPhase(QStringLiteral("Testing"));
        LhaList l = listWithCharset(prog, archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        ProcessSpec spec;
        spec.program = prog;
        spec.args = { QStringLiteral("t") };
        spec.args += kanjiArgs(l.charset);
        spec.args << archive.path;
        spec.onLine = [&](const QString &line, bool) {
            const int tab = line.indexOf(QStringLiteral("\t- "));
            if (tab > 0)
                ctx.setCurrentItem(line.left(tab));
        };
        const ProcessResult pr = runProcess(spec, ctx);
        Result r = processProblem(pr, QStringLiteral("lha"));
        if (!r.ok())
            return r;
        if (pr.exitCode != 0 || pr.stderrData.contains("CRC error"))
            return classify(pr, QStringLiteral("The archive failed its integrity test."));
        return Result::success();
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        if (req.formatId != kFormat)
            return Result::failure(Status::Unsupported, QStringLiteral("lha only writes LHA archives."));
        const QString prog = programPath(QStringLiteral("lha"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("lha"), QStringLiteral("app-arch/lha"));
        Result bad = checkOptions(req.options);
        if (!bad.ok())
            return bad;
        ctx.setPhase(QStringLiteral("Preparing"));
        SourcePlan plan = planSources(req.items, ctx);
        if (!plan.ok())
            return ctx.isCancelled() ? Result::failure(Status::Cancelled, QStringLiteral("Cancelled.")) : Result::failure(Status::Failed, plan.error);
        const QString tmp = tempSiblingPath(req.archivePath, QStringLiteral(".lzh"));
        Result r = runAdd(prog, tmp, plan, req.options, ctx);
        if (!r.ok()) {
            QFile::remove(tmp);
            return r;
        }
        QString err;
        if (!QFileInfo::exists(tmp))
            return Result::failure(Status::Failed, QStringLiteral("lha produced no archive (nothing to add?)."));
        if (!commitTemp(tmp, req.archivePath, &err)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, err);
        }
        r.warnings = optionWarnings(req.options);
        return r;
    }

    Result update(const UpdateRequest &req, OperationContext &ctx) override
    {
        if (!req.renames.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("lha cannot rename entries."));
        const QString prog = programPath(QStringLiteral("lha"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("lha"), QStringLiteral("app-arch/lha"));
        Result bad = checkOptions(req.options);
        if (!bad.ok())
            return bad;
        ctx.setPhase(QStringLiteral("Reading"));
        LhaList l = listWithCharset(prog, req.archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        if (!req.deletes.isEmpty()) {
            QStringList names;
            for (const ArchiveEntry &e : l.entries)
                for (const QString &d : req.deletes)
                    if (isSameOrDescendant(e.path, d)) {
                        names << (e.isDir ? e.path + QLatin1Char('/') : e.path);
                        break;
                    }
            ctx.setPhase(QStringLiteral("Deleting"));
            for (const QStringList &group : chunked(names, 1000)) {
                ProcessSpec spec;
                spec.program = prog;
                spec.args = { QStringLiteral("d") };
                spec.args += kanjiArgs(l.charset);
                spec.args << req.archive.path << group;
                const ProcessResult pr = runProcess(spec, ctx);
                Result r = processProblem(pr, QStringLiteral("lha"));
                if (!r.ok())
                    return r;
                if (pr.exitCode != 0)
                    return classify(pr, QStringLiteral("Deleting entries failed."));
            }
        }
        ctx.setPhase(QStringLiteral("Preparing"));
        std::vector<SourcePlan> plans;
        if (!req.newFolders.isEmpty())
            plans.push_back(planFolders(req.newFolders));
        if (!req.adds.isEmpty())
            plans.push_back(planSources(req.adds, ctx));
        for (SourcePlan &plan : plans) {
            if (!plan.ok())
                return Result::failure(Status::Failed, plan.error);
            Result r = runAdd(prog, req.archive.path, plan, req.options, ctx, l.charset);
            if (!r.ok())
                return r;
        }
        Result r;
        r.warnings = optionWarnings(req.options);
        return r;
    }

private:
    static Result classify(const ProcessResult &pr, const QString &fallback)
    {
        const QString err = QString::fromUtf8(pr.stderrData);
        if (err.contains(QStringLiteral("CRC error")) || err.contains(QStringLiteral("read header")))
            return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (CRC or header error)."), pr.tail());
        if (err.contains(QStringLiteral("Cannot open archive")))
            return Result::failure(Status::NotFound, QStringLiteral("The archive could not be opened."), pr.tail());
        return Result::failure(Status::Failed, fallback, pr.tail());
    }

    static Result checkOptions(const CompressionOptions &o)
    {
        if (!o.password.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("LHA archives cannot be password protected."));
        return Result::success();
    }

    static QStringList optionWarnings(const CompressionOptions &o)
    {
        QStringList w;
        if (o.volumeSize > 0)
            w << QStringLiteral("LHA cannot split archives into volumes; option ignored.");
        if (!o.comment.isEmpty())
            w << QStringLiteral("LHA does not support archive comments; comment ignored.");
        if (!o.storeSymlinks)
            w << QStringLiteral("lha always stores symbolic links as links.");
        return w;
    }

    Result runAdd(const QString &prog, const QString &archivePath, const SourcePlan &plan,
                  const CompressionOptions &o, OperationContext &ctx, const QString &charset = QStringLiteral("utf8")) const
    {
        QString cmd = QStringLiteral("a");
        if (o.level == 0)
            cmd += QLatin1Char('z');
        else if (o.method == QLatin1String("lh5") || o.method == QLatin1String("lh6") || o.method == QLatin1String("lh7"))
            cmd += QStringLiteral("o") + o.method.right(1);
        ProcessSpec spec;
        spec.program = prog;
        spec.workingDirectory = plan.workDir;
        spec.args = { cmd };
        spec.args += kanjiArgs(charset);
        spec.args << archivePath << plan.names;
        ctx.setPhase(QStringLiteral("Compressing"));
        spec.onLine = [&](const QString &line, bool) {
            const int tab = line.indexOf(QStringLiteral("\t- "));
            if (tab > 0)
                ctx.setCurrentItem(line.left(tab));
        };
        const ProcessResult pr = runProcess(spec, ctx);
        Result r = processProblem(pr, QStringLiteral("lha"));
        if (!r.ok())
            return r;
        if (pr.exitCode != 0)
            return classify(pr, QStringLiteral("lha failed to add files."));
        return Result::success();
    }

    LhaList listWithCharset(const QString &prog, const QString &path, OperationContext &ctx) const
    {
        LhaList out;
        if (!QFileInfo::exists(path)) {
            out.result = Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
            return out;
        }
        for (const QString &cs : { QStringLiteral("utf8"), QStringLiteral("sjis") }) {
            ProcessSpec spec;
            spec.program = prog;
            spec.args = { QStringLiteral("vq") };
            spec.args += kanjiArgs(cs);
            spec.args << path;
            spec.timeoutMs = -1;
            out.pr = runProcess(spec, ctx);
            out.result = processProblem(out.pr, QStringLiteral("lha"));
            if (!out.result.ok())
                return out;
            out.charset = cs;
            // AGENT-NOTE: lha only complains for some bad names; with a wrong archive code the raw
            // bytes often pass through, so also check that the output is valid UTF-8.
            const bool badUtf8 = QString::fromUtf8(out.pr.stdoutData).contains(QChar::ReplacementCharacter);
            if (!out.pr.stderrData.contains("iconv() failure") && !badUtf8)
                break;
        }
        out.entries = parseLhaListing(QString::fromUtf8(out.pr.stdoutData));
        if (out.entries.isEmpty() && (out.pr.exitCode != 0 || out.pr.stderrData.contains("read header"))) {
            const QString err = QString::fromUtf8(out.pr.stderrData);
            out.result = Result::failure(err.contains(QStringLiteral("Cannot open")) ? Status::NotFound : Status::Corrupt,
                                         QStringLiteral("Not a valid LHA archive."), out.pr.tail());
        }
        return out;
    }

    mutable ProbeCache m_probe;
};

} // namespace

QList<ArchiveEntry> parseLhaListing(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(
        "^\\s*(?:(\\S+)\\s+)?(?:(\\d+)/(\\d+)\\s+)?(\\d+)\\s+(\\d+)\\s+(\\d+\\.\\d%|\\*{6})\\s+(-\\w+-)\\s+([0-9a-fA-F]{4})"
        "\\s+([A-Z][a-z]{2})\\s+(\\d{1,2})\\s+(\\d{1,2}:\\d{2}|\\d{4})\\s+(.*)$"));
    QList<ArchiveEntry> entries;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch m = re.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        QString name = m.captured(12);
        const QString perm = m.captured(1);
        e.mode = perm.size() == 10 ? modeFromString(perm) : 0;
        e.method = m.captured(7);
        e.isDir = e.method == QLatin1String("-lhd-") || (e.mode & 0170000) == 0040000;
        if ((e.mode & 0170000) == 0120000) {
            e.isSymlink = true;
            const int arrow = name.indexOf(QStringLiteral(" -> "));
            if (arrow > 0) {
                e.linkTarget = name.mid(arrow + 4);
                name = name.left(arrow);
            }
        }
        e.path = safeEntryPath(name);
        if (e.path.isEmpty())
            continue;
        if (!m.captured(2).isEmpty()) {
            e.user = m.captured(2);
            e.group = m.captured(3);
        }
        e.packedSize = m.captured(4).toLongLong();
        e.size = m.captured(5).toLongLong();
        e.crc = m.captured(8).toLower();
        e.modified = parseLhaTime(m.captured(9), m.captured(10), m.captured(11));
        if (e.isDir || e.isSymlink) {
            e.size = 0;
            e.method.clear();
            e.crc.clear();
        } else {
            e.method = e.method.mid(1, e.method.size() - 2);
        }
        entries << e;
    }
    return entries;
}

std::unique_ptr<Engine> createLhaEngine() { return std::make_unique<LhaEngine>(); }

} // namespace qa::special
