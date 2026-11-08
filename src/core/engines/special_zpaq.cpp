// SPDX-License-Identifier: LGPL-3.0-or-later
// ZPAQ engine on /usr/bin/zpaq (7.15).
//
// AGENT-NOTE (journaling semantics): a .zpaq file is an append-only journal of
// versions. `Add` appends a new version; nothing is ever rewritten, so the
// archive only grows. `Delete` appends a version in which the entries are
// marked deleted (zpaq has no delete command: `zpaq a archive name` run from
// an EMPTY working directory records the removal of `name` and its subtree).
// The data stays in the file; old versions can still be reached with
// `zpaq x -until N`. Listings show the newest version only.
// AGENT-NOTE: encrypted archives (-key) encrypt names too; listing without
// the key reports "password incorrect". zpaq never stores symlinks (they are
// skipped silently). `-to` maps absolute source paths to archive paths, so no
// staging is needed. Timestamps are listed in UTC. Updates run in place
// (the journal is append-only, so a failed run leaves earlier versions intact).
// AGENT-NOTE: -only/-not use wildcards; extraction of a selection uses the
// exact-name form `zpaq x arc names... -to dests...` instead.
#include "special_common.h"
#include "special_parsers.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QTimeZone>
#include <functional>

namespace qa::special {
namespace {

const QString kFormat = QStringLiteral("zpaq");

struct ZpaqList {
    Result result;
    ArchiveListing listing;
};

QStringList keyArgs(const QString &pw)
{
    return pw.isEmpty() ? QStringList() : QStringList { QStringLiteral("-key"), pw };
}

class ZpaqEngine : public Engine {
public:
    QString id() const override { return QStringLiteral("zpaq"); }
    QString displayName() const override { return QStringLiteral("ZPAQ (zpaq)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString p = programPath(QStringLiteral("zpaq"));
            s.available = !p.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install app-arch/zpaq");
                return;
            }
            s.programs = { p };
            s.version = probeVersion(p, {}, QStringLiteral("zpaq v([0-9.]+)"));
            s.notes = QStringLiteral("Journaling: add/delete append versions and the file only grows. "
                                     "Symbolic links are not stored. Passwords are passed on the command line.");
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
        const QString prog = programPath(QStringLiteral("zpaq"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("zpaq"), QStringLiteral("app-arch/zpaq"));
        ZpaqList l = doList(prog, archive.path, password, ctx);
        if (!l.result.ok())
            return l.result;
        out = l.listing;
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("zpaq"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("zpaq"), QStringLiteral("app-arch/zpaq"));
        ctx.setPhase(QStringLiteral("Reading"));
        ZpaqList l = doList(prog, req.archive.path, req.password, ctx);
        if (!l.result.ok())
            return l.result;
        ctx.setPhase(QStringLiteral("Extracting"));
        const QString dest = QDir::cleanPath(req.destination);
        qint64 expected = l.listing.entries.size();
        qint64 done = 0;
        const QList<QStringList> groups = req.entries.isEmpty() ? QList<QStringList> { {} } : chunked(req.entries, 300);
        for (const QStringList &group : groups) {
            QStringList args = { QStringLiteral("x"), req.archive.path };
            if (group.isEmpty()) {
                args << QStringLiteral("-to") << dest;
            } else {
                args << group << QStringLiteral("-to");
                for (const QString &e : group)
                    args << dest + QLatin1Char('/') + e;
            }
            args << QStringLiteral("-force") << keyArgs(req.password);
            Result r = run(prog, args, QString(), !req.password.isEmpty(), ctx, [&](const QString &line) {
                if (line.startsWith(QStringLiteral("> "))) {
                    ctx.setCurrentItem(line.mid(2));
                    if (expected > 0)
                        ctx.setFraction(qMin(1.0, double(++done) / double(expected)));
                }
            });
            if (!r.ok())
                return r;
        }
        return Result::success();
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("zpaq"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("zpaq"), QStringLiteral("app-arch/zpaq"));
        ctx.setPhase(QStringLiteral("Testing"));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        QStringList args = { QStringLiteral("x"), archive.path, QStringLiteral("-test") };
        args << keyArgs(password);
        return run(prog, args, QString(), !password.isEmpty(), ctx, [&](const QString &line) {
            if (line.startsWith(QStringLiteral("> ")))
                ctx.setCurrentItem(line.mid(2));
        });
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        if (req.formatId != kFormat)
            return Result::failure(Status::Unsupported, QStringLiteral("zpaq only writes ZPAQ archives."));
        const QString prog = programPath(QStringLiteral("zpaq"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("zpaq"), QStringLiteral("app-arch/zpaq"));
        const QString tmp = tempSiblingPath(req.archivePath, QStringLiteral(".zpaq"));
        Result r = runAdd(prog, tmp, req.items, req.options, req.options.password, ctx);
        if (!r.ok()) {
            QFile::remove(tmp);
            return r;
        }
        QString err;
        if (!QFileInfo::exists(tmp))
            return Result::failure(Status::Failed, QStringLiteral("zpaq produced no archive."));
        if (!commitTemp(tmp, req.archivePath, &err)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, err);
        }
        return r;
    }

    Result update(const UpdateRequest &req, OperationContext &ctx) override
    {
        if (!req.renames.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("zpaq cannot rename entries."));
        const QString prog = programPath(QStringLiteral("zpaq"));
        if (prog.isEmpty())
            return toolMissing(QStringLiteral("zpaq"), QStringLiteral("app-arch/zpaq"));
        if (!QFileInfo::exists(req.archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        const QString pw = req.password;
        if (!req.deletes.isEmpty()) {
            ctx.setPhase(QStringLiteral("Deleting"));
            QTemporaryDir empty;
            if (!empty.isValid())
                return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary directory."));
            for (const QStringList &group : chunked(req.deletes, 300)) {
                QStringList args = { QStringLiteral("a"), req.archive.path };
                args << group << keyArgs(pw);
                Result r = run(prog, args, empty.path(), !pw.isEmpty(), ctx, {}, true);
                if (!r.ok())
                    return r;
            }
        }
        Result result;
        if (!req.newFolders.isEmpty()) {
            SourcePlan plan = planFolders(req.newFolders);
            if (!plan.ok())
                return Result::failure(Status::Failed, plan.error);
            QList<SourceItem> items;
            for (const QString &top : plan.names)
                items << SourceItem { plan.workDir + QLatin1Char('/') + top, top };
            Result r = runAdd(prog, req.archive.path, items, req.options, pw, ctx);
            if (!r.ok())
                return r;
        }
        if (!req.adds.isEmpty()) {
            result = runAdd(prog, req.archive.path, req.adds, req.options, pw, ctx);
            if (!result.ok())
                return result;
        }
        return result;
    }

private:
    Result runAdd(const QString &prog, const QString &archivePath, const QList<SourceItem> &items,
                  const CompressionOptions &o, const QString &password, OperationContext &ctx) const
    {
        Result out;
        if (items.isEmpty())
            return out;
        QStringList args = { QStringLiteral("a"), archivePath };
        QStringList dests;
        int skippedLinks = 0;
        for (const SourceItem &it : items) {
            const QFileInfo fi(it.sourcePath);
            if (fi.isSymLink()) {
                ++skippedLinks;
                continue;
            }
            args << QDir::cleanPath(it.sourcePath);
            dests << normalizeEntryPath(it.archivePath);
            if (fi.isDir()) {
                QDirIterator di(it.sourcePath, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                                QDirIterator::Subdirectories);
                while (di.hasNext()) {
                    di.next();
                    if (di.fileInfo().isSymLink())
                        ++skippedLinks;
                }
            }
        }
        if (dests.isEmpty())
            return Result::failure(Status::Failed, QStringLiteral("Nothing to add."));
        args << QStringLiteral("-to") << dests;
        QString method = o.method;
        if (method.isEmpty() || method.toInt() < 0 || method.toInt() > 5)
            method = QString::number(mapLevel(o.level, 0, 5, 1));
        args << QStringLiteral("-method") << method << QStringLiteral("-force");
        if (o.threads > 0)
            args << QStringLiteral("-threads") << QString::number(o.threads);
        args << keyArgs(password);
        ctx.setPhase(QStringLiteral("Compressing"));
        qint64 added = 0;
        out = run(prog, args, QString(), !password.isEmpty(), ctx, [&](const QString &line) {
            if (line.startsWith(QStringLiteral("+ "))) {
                ctx.setCurrentItem(line.mid(2));
                ++added;
            }
        });
        if (!out.ok())
            return out;
        if (skippedLinks > 0)
            out.warnings << QStringLiteral("%1 symbolic link(s) were skipped: zpaq cannot store links.").arg(skippedLinks);
        if (o.volumeSize > 0)
            out.warnings << QStringLiteral("zpaq cannot split archives into volumes; option ignored.");
        if (!o.comment.isEmpty())
            out.warnings << QStringLiteral("zpaq does not support archive comments; comment ignored.");
        if (o.encryptHeaders)
            out.warnings << QStringLiteral("zpaq always encrypts names together with data when a password is set.");
        return out;
    }

    Result run(const QString &prog, const QStringList &args, const QString &cwd, bool passwordGiven,
               OperationContext &ctx, const std::function<void(const QString &)> &onLine, bool deleting = false) const
    {
        ProcessSpec spec;
        spec.program = prog;
        spec.args = args;
        spec.workingDirectory = cwd;
        spec.onLine = [&](const QString &line, bool) {
            if (onLine)
                onLine(line);
        };
        const ProcessResult pr = runProcess(spec, ctx);
        return interpret(pr, passwordGiven, deleting);
    }

    static Result interpret(const ProcessResult &pr, bool passwordGiven, bool deleting = false)
    {
        Result r = processProblem(pr, QStringLiteral("zpaq"));
        if (!r.ok())
            return r;
        const QString text = QString::fromUtf8(pr.stdoutData) + QString::fromUtf8(pr.stderrData);
        if (text.contains(QStringLiteral("password incorrect")))
            return Result::failure(passwordGiven ? Status::WrongPassword : Status::PasswordRequired,
                                   passwordGiven ? QStringLiteral("The password was rejected.")
                                                 : QStringLiteral("This archive is password protected."), pr.tail());
        // Deleting runs name entries that do not exist on disk on purpose ("x: No such file").
        if (!deleting && text.contains(QStringLiteral("No such file or directory")))
            return Result::failure(Status::NotFound, QStringLiteral("Archive or file not found."), pr.tail());
        static const QRegularExpression bad(QStringLiteral("\\((\\d+) errors?\\)"));
        const QRegularExpressionMatch m = bad.match(text);
        if ((m.hasMatch() && m.captured(1).toInt() > 0) || text.contains(QStringLiteral("checksum error")) || text.contains(QStringLiteral("Skipping block"))
            || text.contains(QStringLiteral("Unexpected journaling block"))
            || text.contains(QStringLiteral("(with warnings)")))
            return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (data errors)."), pr.tail());
        if ((pr.exitCode != 0 && !deleting) || text.contains(QStringLiteral("(with errors)")))
            return Result::failure(Status::Failed, QStringLiteral("zpaq failed."), pr.tail());
        return Result::success();
    }

    ZpaqList doList(const QString &prog, const QString &path, const QString &password, OperationContext &ctx) const
    {
        ZpaqList out;
        if (!QFileInfo::exists(path)) {
            out.result = Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
            return out;
        }
        ProcessSpec spec;
        spec.program = prog;
        spec.args = { QStringLiteral("l"), path };
        spec.args << keyArgs(password);
        const ProcessResult pr = runProcess(spec, ctx);
        out.result = interpret(pr, !password.isEmpty());
        if (!out.result.ok())
            return out;
        const QString text = QString::fromUtf8(pr.stdoutData);
        out.listing.entries = parseZpaqListing(text, &out.listing.info);
        out.listing.info.formatId = kFormat;
        out.listing.info.engineId = id();
        out.listing.info.physicalSize = QFileInfo(path).size();
        if (!password.isEmpty()) {
            out.listing.info.encryptedEntries = true;
            out.listing.info.encryptedHeaders = true;
        }
        return out;
    }

    mutable ProbeCache m_probe;
};

} // namespace

QList<ArchiveEntry> parseZpaqListing(const QString &text, ArchiveInfo *info)
{
    static const QRegularExpression re(QStringLiteral(
        "^[-#+?^=]\\s+(\\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d:\\d\\d)\\s+(\\d+)\\s+(?:(d?)(\\d{4,5})\\s+)?(.+)$"));
    static const QRegularExpression head(QStringLiteral("^(.*): (\\d+) versions?, (\\d+) files?, (\\d+) fragments?, ([\\d.]+) MB"));
    QList<ArchiveEntry> entries;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch h = head.match(line);
        if (h.hasMatch() && info) {
            info->extra.insert(QStringLiteral("versions"), h.captured(2).toInt());
            info->extra.insert(QStringLiteral("fragments"), h.captured(4).toInt());
            continue;
        }
        const QRegularExpressionMatch m = re.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        QString name = m.captured(5);
        e.isDir = m.captured(3) == QLatin1String("d") || name.endsWith(QLatin1Char('/'));
        e.path = safeEntryPath(name);
        if (e.path.isEmpty())
            continue;
        QDateTime t = QDateTime::fromString(m.captured(1), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        t.setTimeZone(QTimeZone::UTC);
        e.modified = t;
        e.size = e.isDir ? 0 : m.captured(2).toLongLong();
        if (!m.captured(4).isEmpty()) {
            bool ok = false;
            const quint32 perm = m.captured(4).toUInt(&ok, 8);
            if (ok)
                e.mode = (e.isDir ? 0040000 : 0100000) | (perm & 07777);
        }
        entries << e;
    }
    if (info) {
        info->formatName = QStringLiteral("ZPAQ");
        info->solid = true;
    }
    return entries;
}

std::unique_ptr<Engine> createZpaqEngine() { return std::make_unique<ZpaqEngine>(); }

} // namespace qa::special
