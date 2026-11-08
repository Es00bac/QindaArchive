// SPDX-License-Identifier: LGPL-3.0-or-later
// ARJ engine on /usr/bin/arj (ARJ32 3.10, Linux port).
//
// AGENT-NOTE: `arj a -r dir` is useless here: with -r it only finds files of
// the directory itself, loses nested ones and never stores directory entries.
// What works: -a1 (allow directories/symlinks/special files) plus an explicit
// @-style list file `!list` naming every file, directory and symlink; with
// that, empty folders, permissions, mtimes and symlinks (as "SymLink ->")
// round-trip. We enumerate the tree ourselves and pass it as a list file.
// AGENT-NOTE: `arj v` (not `l`) shows full paths. Passwords use -g<pw> and are
// therefore visible in the process list (no alternative on the command line).
// Archive passwords: no password + encrypted entry => exit 1 and
// "password encrypted, Skipped"; wrong password => exit 3 "Bad file data".
// ARJ cannot tell a wrong password from corruption, so a failing data error
// with a password supplied on an encrypted archive is reported as WrongPassword.
// AGENT-NOTE: ARJ has no wildcard-off switch; names with * ? may over-match.
// Symlink targets with absolute paths are stored as-is.
#include "special_common.h"
#include "special_parsers.h"
#include <QFile>
#include <QFileInfo>

namespace qa::special {
namespace {

const QString kFormat = QStringLiteral("arj");

QDateTime parseArjTime(const QString &s)
{
    // yy-MM-dd HH:mm:ss; two-digit years: >= 80 is 19xx.
    const int yy = s.left(2).toInt();
    const QDate d((yy >= 80 ? 1900 : 2000) + yy, s.mid(3, 2).toInt(), s.mid(6, 2).toInt());
    const QTime t = QTime::fromString(s.mid(9), QStringLiteral("HH:mm:ss"));
    return d.isValid() && t.isValid() ? QDateTime(d, t) : QDateTime();
}

quint32 unixMode(const QString &s)
{
    quint32 mode = 0;
    for (int i = 0; i < 9; ++i)
        if (s.at(i + 1) != QLatin1Char('-'))
            mode |= 1u << (8 - i);
    switch (s.at(0).toLatin1()) {
    case 'd': mode |= 0040000; break;
    case 'l': case 'u': mode |= 0120000; break;
    default: mode |= 0100000; break;
    }
    return mode;
}

QString passwordArg(const QString &pw) { return QStringLiteral("-g") + pw; }

struct ArjList {
    Result result;
    ArchiveListing listing;
    ProcessResult pr;
};

class ArjEngine : public Engine {
public:
    QString id() const override { return QStringLiteral("arj"); }
    QString displayName() const override { return QStringLiteral("ARJ (arj)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString p = programPath(QStringLiteral("arj"));
            s.available = !p.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install app-arch/arj");
                return;
            }
            s.programs = { p };
            s.version = probeVersion(p, {}, QStringLiteral("ARJ\\S* v ([0-9.]+)"));
            s.notes = QStringLiteral("DOS-era format: no renames, no header encryption, no volumes here. "
                                     "Passwords are passed on the command line.");
        });
        return m_probe.status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        if (formatId != kFormat || !probe().available)
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test | Capability::Create | Capability::Add
            | Capability::Delete | Capability::Encrypt | Capability::ReadPassword;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx, ArchiveListing &out) override
    {
        Q_UNUSED(password)  // names are never encrypted; listing needs no password
        const QString prog = programPath(QStringLiteral("arj"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("arj"), QStringLiteral("app-arch/arj"));
        ArjList l = doList(prog, archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        out = l.listing;
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("arj"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("arj"), QStringLiteral("app-arch/arj"));
        ctx.setPhase(QStringLiteral("Reading"));
        ArjList l = doList(prog, req.archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        ctx.setPhase(QStringLiteral("Extracting"));
        std::unique_ptr<TempListFile> names;
        QStringList args = { QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-i"),
                             QStringLiteral("-ht") + req.destination };
        if (!req.password.isEmpty())
            args << passwordArg(req.password);
        args << req.archive.path;
        qint64 expected = l.listing.entries.size();
        if (!req.entries.isEmpty()) {
            names = std::make_unique<TempListFile>(req.entries);
            if (!names->isValid())
                return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary list file."));
            args << QStringLiteral("!") + names->path();
            expected = req.entries.size();
        }
        return runChecked(prog, args, QString(), l.listing.info.encryptedEntries, !req.password.isEmpty(), expected, ctx,
                          QStringLiteral("Extraction failed."));
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("arj"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("arj"), QStringLiteral("app-arch/arj"));
        ctx.setPhase(QStringLiteral("Testing"));
        ArjList l = doList(prog, archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        QStringList args = { QStringLiteral("t"), QStringLiteral("-i") };
        if (!password.isEmpty())
            args << passwordArg(password);
        args << archive.path;
        return runChecked(prog, args, QString(), l.listing.info.encryptedEntries, !password.isEmpty(),
                          l.listing.entries.size(), ctx, QStringLiteral("The archive failed its integrity test."));
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        if (req.formatId != kFormat)
            return Result::failure(Status::Unsupported, QStringLiteral("arj only writes ARJ archives."));
        const QString prog = programPath(QStringLiteral("arj"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("arj"), QStringLiteral("app-arch/arj"));
        ctx.setPhase(QStringLiteral("Preparing"));
        SourcePlan plan = planSources(req.items, ctx);
        if (!plan.ok())
            return ctx.isCancelled() ? Result::failure(Status::Cancelled, QStringLiteral("Cancelled.")) : Result::failure(Status::Failed, plan.error);
        const QString tmp = tempSiblingPath(req.archivePath, QStringLiteral(".arj"));
        Result r = runAdd(prog, tmp, plan, req.options, QString(), ctx);
        if (!r.ok()) {
            QFile::remove(tmp);
            return r;
        }
        QString err;
        if (!QFileInfo::exists(tmp))
            return Result::failure(Status::Failed, QStringLiteral("arj produced no archive."));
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
            return Result::failure(Status::Unsupported, QStringLiteral("ARJ cannot rename entries."));
        const QString prog = programPath(QStringLiteral("arj"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("arj"), QStringLiteral("app-arch/arj"));
        ctx.setPhase(QStringLiteral("Reading"));
        ArjList l = doList(prog, req.archive.path, ctx);
        if (!l.result.ok())
            return l.result;
        if (!req.deletes.isEmpty()) {
            QStringList names;
            for (const ArchiveEntry &e : l.listing.entries)
                for (const QString &d : req.deletes)
                    if (isSameOrDescendant(e.path, d)) {
                        names << e.path;
                        break;
                    }
            if (!names.isEmpty()) {
                ctx.setPhase(QStringLiteral("Deleting"));
                TempListFile list(names);
                const QStringList args = { QStringLiteral("d"), QStringLiteral("-y"), QStringLiteral("-i"), req.archive.path,
                                           QStringLiteral("!") + list.path() };
                Result r = runChecked(prog, args, QString(), false, false, names.size(), ctx, QStringLiteral("Deleting entries failed."));
                if (!r.ok())
                    return r;
            }
        }
        std::vector<SourcePlan> plans;
        if (!req.newFolders.isEmpty())
            plans.push_back(planFolders(req.newFolders));
        if (!req.adds.isEmpty())
            plans.push_back(planSources(req.adds, ctx));
        for (SourcePlan &plan : plans) {
            if (!plan.ok())
                return Result::failure(Status::Failed, plan.error);
            Result r = runAdd(prog, req.archive.path, plan, req.options, req.password, ctx);
            if (!r.ok())
                return r;
        }
        Result r;
        r.warnings = optionWarnings(req.options);
        return r;
    }

private:
    static QStringList optionWarnings(const CompressionOptions &o)
    {
        QStringList w;
        if (o.encryptHeaders)
            w << QStringLiteral("ARJ cannot hide file names; only file data is encrypted.");
        if (o.volumeSize > 0)
            w << QStringLiteral("Volumes are not supported by this ARJ backend; option ignored.");
        if (!o.comment.isEmpty())
            w << QStringLiteral("Archive comments are not supported by this ARJ backend; comment ignored.");
        if (!o.storeSymlinks)
            w << QStringLiteral("arj always stores symbolic links as links.");
        if (!o.solid)
            w << QStringLiteral("ARJ is never solid; option ignored.");
        return w;
    }

    Result runChecked(const QString &prog, const QStringList &args, const QString &cwd, bool encrypted, bool passwordGiven,
                      qint64 expected, OperationContext &ctx, const QString &failureText) const
    {
        static const QRegularExpression itemRe(QStringLiteral("^(?:Adding|Replacing|Freshening|Extracting|Testing|Deleting)\\s+(.*?)(?:\\s{2,}|$)"));
        qint64 done = 0;
        ProcessSpec spec;
        spec.program = prog;
        spec.args = args;
        spec.workingDirectory = cwd;
        spec.onLine = [&](const QString &line, bool) {
            const QRegularExpressionMatch m = itemRe.match(line);
            if (m.hasMatch()) {
                ctx.setCurrentItem(m.captured(1));
                if (expected > 0 && line.startsWith(QStringLiteral("Adding")) == false)
                    ctx.setFraction(qMin(1.0, double(++done) / double(expected)));
            }
        };
        // AGENT-NOTE: arj sleeps ~4 s after every file that fails the password check, so a wrong
        // password on a large archive would take minutes; stop at the first "Bad file data".
        bool stopped = false;
        const bool watch = encrypted && passwordGiven;
        const ProcessResult pr = runProcessStoppable(spec, ctx, [&](const QString &line) {
            return watch && line.contains(QStringLiteral("Bad file data"));
        }, &stopped);
        Result r = processProblem(pr, QStringLiteral("arj"));
        if (!r.ok())
            return r;
        if (stopped)
            return Result::failure(Status::WrongPassword, QStringLiteral("The password was rejected (or the data is damaged)."), pr.tail());
        const QString text = QString::fromUtf8(pr.stdoutData) + QString::fromUtf8(pr.stderrData);
        if (text.contains(QStringLiteral("password encrypted")) && !passwordGiven)
            return Result::failure(Status::PasswordRequired, QStringLiteral("This archive is password protected."), pr.tail());
        if (pr.exitCode == 0)
            return Result::success();
        if (encrypted && passwordGiven && (pr.exitCode == 3 || text.contains(QStringLiteral("Bad file data"))))
            return Result::failure(Status::WrongPassword, QStringLiteral("The password was rejected (or the data is damaged)."), pr.tail());
        if (pr.exitCode == 3 || text.contains(QStringLiteral("CRC error")) || text.contains(QStringLiteral("Bad file data")))
            return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (CRC error)."), pr.tail());
        if (text.contains(QStringLiteral("Can't find")) && pr.exitCode == 6)
            return Result::failure(Status::NotFound, QStringLiteral("Archive or entry not found."), pr.tail());
        return Result::failure(Status::Failed, failureText, pr.tail());
    }

    Result runAdd(const QString &prog, const QString &archivePath, const SourcePlan &plan, const CompressionOptions &o,
                  const QString &existingPassword, OperationContext &ctx) const
    {
        const QStringList paths = enumerateTree(plan.workDir, plan.names);
        TempListFile list(paths);
        if (!list.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary list file."));
        QStringList args = { QStringLiteral("a"), QStringLiteral("-y"), QStringLiteral("-a1"), QStringLiteral("-i") };
        if (o.level >= 0) {
            static const int byLevel[10] = { 0, 4, 4, 3, 3, 2, 2, 1, 1, 1 };
            args << QStringLiteral("-m%1").arg(byLevel[qMin(o.level, 9)]);
        }
        const QString pw = o.password.isEmpty() ? existingPassword : o.password;
        if (!pw.isEmpty())
            args << passwordArg(pw);
        args << archivePath << QStringLiteral("!") + list.path();
        ctx.setPhase(QStringLiteral("Compressing"));
        qint64 done = 0;
        static const QRegularExpression itemRe(QStringLiteral("^(?:Adding|Replacing)\\s+(.*?)(?:\\s{2,}|$)"));
        ProcessSpec spec;
        spec.program = prog;
        spec.args = args;
        spec.workingDirectory = plan.workDir;
        spec.onLine = [&](const QString &line, bool) {
            const QRegularExpressionMatch m = itemRe.match(line);
            if (m.hasMatch()) {
                ctx.setCurrentItem(m.captured(1));
                if (!paths.isEmpty())
                    ctx.setFraction(qMin(1.0, double(++done) / double(paths.size())));
            }
        };
        const ProcessResult pr = runProcess(spec, ctx);
        Result r = processProblem(pr, QStringLiteral("arj"));
        if (!r.ok())
            return r;
        if (pr.exitCode != 0)
            return Result::failure(Status::Failed, QStringLiteral("arj failed to add files."), pr.tail());
        return Result::success();
    }

    ArjList doList(const QString &prog, const QString &path, OperationContext &ctx) const
    {
        ArjList out;
        if (!QFileInfo::exists(path)) {
            out.result = Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
            return out;
        }
        ProcessSpec spec;
        spec.program = prog;
        spec.args = { QStringLiteral("v"), path };
        out.pr = runProcess(spec, ctx);
        out.result = processProblem(out.pr, QStringLiteral("arj"));
        if (!out.result.ok())
            return out;
        const QString text = QString::fromUtf8(out.pr.stdoutData);
        out.listing.entries = parseArjListing(text, &out.listing.info);
        if (out.listing.entries.isEmpty() && (out.pr.exitCode != 0 || text.contains(QStringLiteral("is not an ARJ archive")))) {
            out.result = Result::failure(Status::Corrupt, QStringLiteral("Not a valid ARJ archive."), out.pr.tail());
            return out;
        }
        out.listing.info.formatId = kFormat;
        out.listing.info.engineId = id();
        out.listing.info.physicalSize = QFileInfo(path).size();
        return out;
    }

    mutable ProbeCache m_probe;
};

} // namespace

QList<ArchiveEntry> parseArjListing(const QString &text, ArchiveInfo *info)
{
    static const QRegularExpression seqRe(QStringLiteral("^(\\d{3,})\\) (.*)$"));
    static const QRegularExpression detailRe(QStringLiteral(
        "^\\s*\\d+\\s+(\\S+)\\s+(\\d+)\\s+(\\d+)\\s+[\\d.]+\\s+(\\d\\d-\\d\\d-\\d\\d \\d\\d:\\d\\d:\\d\\d)\\s+(\\S+)\\s+\\S+\\s+(\\+?)(\\d)(\\d?)\\s*$"));
    static const QRegularExpression linkRe(QStringLiteral("^\\s+(?:SymLink|HardLink)\\s+->\\s+(.*)$"));
    QList<ArchiveEntry> entries;
    ArchiveEntry cur;
    bool have = false;
    int idx = 0;
    QStringList methods;
    auto flush = [&] {
        if (have && !cur.path.isEmpty())
            entries << cur;
        have = false;
    };
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch seq = seqRe.match(line);
        if (seq.hasMatch()) {
            flush();
            cur = ArchiveEntry();
            cur.path = safeEntryPath(seq.captured(2));
            cur.index = idx++;
            have = true;
            continue;
        }
        if (!have)
            continue;
        const QRegularExpressionMatch d = detailRe.match(line);
        if (d.hasMatch()) {
            cur.size = d.captured(2).toLongLong();
            cur.packedSize = d.captured(3).toLongLong();
            cur.modified = parseArjTime(d.captured(4));
            const QString attr = d.captured(5);
            static const QRegularExpression unixAttr(QStringLiteral("^[-dlucbps][-rwxsStT]{9}$"));
            if (unixAttr.match(attr).hasMatch()) {
                cur.mode = unixMode(attr);
                cur.isDir = attr.at(0) == QLatin1Char('d');
                cur.isSymlink = attr.at(0) == QLatin1Char('u') || attr.at(0) == QLatin1Char('l');
            } else {
                cur.attributes = attr;
                cur.isDir = attr.contains(QLatin1Char('D'));
            }
            const QString method = d.captured(7);
            cur.encrypted = !d.captured(8).isEmpty() && d.captured(8) != QLatin1String("0");
            if (cur.encrypted && info)
                info->encryptedEntries = true;
            if (!cur.isDir && !cur.isSymlink) {
                cur.method = QStringLiteral("Method ") + method;
                if (!methods.contains(cur.method))
                    methods << cur.method;
            }
            continue;
        }
        const QRegularExpressionMatch lk = linkRe.match(line);
        if (lk.hasMatch()) {
            cur.linkTarget = lk.captured(1);
            cur.isSymlink = true;
        }
    }
    flush();
    if (info) {
        info->formatName = QStringLiteral("ARJ");
        info->method = methods.join(QLatin1String(", "));
        info->solid = false;
        static const QRegularExpression created(QStringLiteral("Archive created: ([^,]+), modified: (.+)"));
        const QRegularExpressionMatch m = created.match(text);
        if (m.hasMatch())
            info->extra.insert(QStringLiteral("created"), m.captured(1).trimmed());
    }
    return entries;
}

std::unique_ptr<Engine> createArjEngine() { return std::make_unique<ArjEngine>(); }

} // namespace qa::special
