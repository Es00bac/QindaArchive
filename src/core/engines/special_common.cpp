// SPDX-License-Identifier: LGPL-3.0-or-later
#include "special_common.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <thread>

namespace qa::special {

QString programPath(const QString &name)
{
    return findProgram({ name });
}

QString probeVersion(const QString &program, const QStringList &args, const QString &pattern)
{
    OperationContext ctx;
    ProcessSpec spec;
    spec.program = program;
    spec.args = args;
    spec.timeoutMs = 10000;
    const ProcessResult pr = runProcess(spec, ctx);
    if (!pr.started)
        return {};
    const QString text = QString::fromUtf8(pr.stdoutData) + QLatin1Char('\n') + QString::fromUtf8(pr.stderrData);
    const QRegularExpressionMatch m = QRegularExpression(pattern).match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

Result toolMissing(const QString &tool, const QString &gentooPackage)
{
    return Result::failure(Status::ToolMissing,
                           QStringLiteral("%1 is not installed. Install %2.").arg(tool, gentooPackage));
}

Result processProblem(const ProcessResult &pr, const QString &tool)
{
    if (pr.cancelled)
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    if (!pr.started)
        return Result::failure(Status::ToolMissing, QStringLiteral("Could not start %1: %2").arg(tool, pr.errorString));
    if (pr.timedOut)
        return Result::failure(Status::Failed, QStringLiteral("%1 timed out.").arg(tool), pr.tail());
    if (pr.crashed)
        return Result::failure(Status::Failed, QStringLiteral("%1 crashed.").arg(tool), pr.tail());
    return Result::success();
}

ProcessResult runProcessStoppable(ProcessSpec spec, OperationContext &outer,
                                  const std::function<bool(const QString &)> &stopWhen, bool *stopped)
{
    OperationContext inner;
    std::atomic_bool done { false };
    std::atomic_bool stop { false };
    const auto userLine = spec.onLine;
    spec.onLine = [&](const QString &line, bool err) {
        if (userLine)
            userLine(line, err);
        if (stopWhen && stopWhen(line)) {
            stop = true;
            inner.cancel();
        }
    };
    std::thread watcher([&] {
        while (!done.load()) {
            if (outer.isCancelled())
                inner.cancel();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
    ProcessResult pr = runProcess(spec, inner);
    done = true;
    watcher.join();
    if (stopped)
        *stopped = stop.load() && !outer.isCancelled();
    if (pr.cancelled && !outer.isCancelled())
        pr.cancelled = false;  // stopped by us, not by the user
    return pr;
}

QString tempSiblingPath(const QString &finalPath, const QString &extension)
{
    const QFileInfo fi(finalPath);
    for (;;) {
        const QString name = QStringLiteral(".%1.qa-%2%3").arg(fi.fileName())
                                 .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0')).arg(extension);
        const QString path = fi.absolutePath() + QLatin1Char('/') + name;
        if (!QFileInfo::exists(path))
            return path;
    }
}

bool commitTemp(const QString &tmp, const QString &finalPath, QString *error)
{
    if (::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(finalPath).constData()) == 0)
        return true;
    if (error)
        *error = QStringLiteral("Could not move the finished archive into place.");
    return false;
}

QList<QStringList> chunked(const QStringList &items, int size)
{
    QList<QStringList> out;
    for (qsizetype i = 0; i < items.size(); i += size)
        out << items.mid(i, size);
    return out;
}

void removeTreeForce(const QString &path)
{
    QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        QFile::setPermissions(it.filePath(), QFile::permissions(it.filePath()) | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadOwner);
    }
    QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadOwner);
    QDir(path).removeRecursively();
}

namespace {

void copyTimes(const QString &from, const QString &to)
{
    struct stat st {};
    if (::lstat(QFile::encodeName(from).constData(), &st) != 0)
        return;
    const struct timespec ts[2] = { st.st_atim, st.st_mtim };
    ::utimensat(AT_FDCWD, QFile::encodeName(to).constData(), ts, AT_SYMLINK_NOFOLLOW);
}

bool stageOne(const QString &src, const QString &dst, OperationContext &ctx, QString *error)
{
    if (ctx.isCancelled()) {
        *error = QStringLiteral("Cancelled.");
        return false;
    }
    const QFileInfo fi(src);
    // Merge semantics: an existing directory receives a directory; anything else is replaced.
    const QFileInfo existing(dst);
    if (existing.isSymLink() || (existing.exists() && !(existing.isDir() && fi.isDir() && !fi.isSymLink()))) {
        if (existing.isDir() && !existing.isSymLink())
            removeTreeForce(dst);
        else
            QFile::remove(dst);
    }
    if (fi.isSymLink()) {
        char buf[4096];
        const ssize_t n = ::readlink(QFile::encodeName(src).constData(), buf, sizeof buf - 1);
        if (n < 0 || ::symlink(QByteArray(buf, n).constData(), QFile::encodeName(dst).constData()) != 0) {
            *error = QStringLiteral("Could not stage link %1").arg(src);
            return false;
        }
        return true;
    }
    if (fi.isDir()) {
        if (!QDir().mkpath(dst)) {
            *error = QStringLiteral("Could not stage folder %1").arg(src);
            return false;
        }
        const QDir dir(src);
        const QStringList names = dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QString &n : names)
            if (!stageOne(src + QLatin1Char('/') + n, dst + QLatin1Char('/') + n, ctx, error))
                return false;
        QFile::setPermissions(dst, QFile::permissions(src));
        copyTimes(src, dst);
        return true;
    }
    if (::link(QFile::encodeName(src).constData(), QFile::encodeName(dst).constData()) == 0)
        return true;
    if (!QFile::copy(src, dst)) {
        *error = QStringLiteral("Could not stage %1").arg(src);
        return false;
    }
    copyTimes(src, dst);
    return true;
}

} // namespace

SourcePlan planSources(const QList<SourceItem> &items, OperationContext &ctx)
{
    SourcePlan plan;
    bool direct = !items.isEmpty();
    QString parent;
    QSet<QString> seen;
    for (const SourceItem &it : items) {
        const QFileInfo fi(it.sourcePath);
        if (!fi.isAbsolute()) { plan.error = QStringLiteral("Source path is not absolute: %1").arg(it.sourcePath); return plan; }
        const QString name = fi.fileName();
        const QString ap = normalizeEntryPath(it.archivePath);
        if (ap != name || seen.contains(name))
            direct = false;
        seen.insert(name);
        if (parent.isEmpty())
            parent = fi.absolutePath();
        else if (parent != fi.absolutePath())
            direct = false;
    }
    if (direct) {
        plan.workDir = parent;
        plan.names = QStringList(seen.begin(), seen.end());
        plan.names.sort();
        return plan;
    }
    plan.stage = std::make_unique<QTemporaryDir>();
    if (!plan.stage->isValid()) { plan.error = QStringLiteral("Could not create a staging directory."); plan.stage.reset(); return plan; }
    plan.workDir = plan.stage->path();
    QSet<QString> tops;
    for (const SourceItem &it : items) {
        const QString ap = normalizeEntryPath(it.archivePath);
        if (!isSafeRelativePath(ap)) { plan.error = QStringLiteral("Unsafe archive path: %1").arg(ap); return plan; }
        QDir().mkpath(QFileInfo(plan.workDir + QLatin1Char('/') + ap).absolutePath());
        QString err;
        if (!stageOne(it.sourcePath, plan.workDir + QLatin1Char('/') + ap, ctx, &err)) { plan.error = err; return plan; }
        tops.insert(ap.section(QLatin1Char('/'), 0, 0));
    }
    plan.names = QStringList(tops.begin(), tops.end());
    plan.names.sort();
    return plan;
}

bool mergeInto(const SourcePlan &plan, const QString &dstRoot, OperationContext &ctx, QString *error)
{
    for (const QString &n : plan.names)
        if (!stageOne(plan.workDir + QLatin1Char('/') + n, dstRoot + QLatin1Char('/') + n, ctx, error))
            return false;
    return true;
}

SourcePlan planFolders(const QStringList &folders)
{
    SourcePlan plan;
    plan.stage = std::make_unique<QTemporaryDir>();
    if (!plan.stage->isValid()) { plan.error = QStringLiteral("Could not create a staging directory."); plan.stage.reset(); return plan; }
    plan.workDir = plan.stage->path();
    QSet<QString> tops;
    for (const QString &f : folders) {
        const QString ap = normalizeEntryPath(f);
        if (!isSafeRelativePath(ap)) { plan.error = QStringLiteral("Unsafe archive path: %1").arg(ap); return plan; }
        QDir().mkpath(plan.workDir + QLatin1Char('/') + ap);
        tops.insert(ap.section(QLatin1Char('/'), 0, 0));
    }
    plan.names = QStringList(tops.begin(), tops.end());
    plan.names.sort();
    return plan;
}

QStringList enumerateTree(const QString &workDir, const QStringList &names)
{
    QStringList out;
    const QDir base(workDir);
    for (const QString &n : names) {
        out << n;
        const QFileInfo fi(base.filePath(n));
        if (fi.isDir() && !fi.isSymLink()) {
            QDirIterator it(fi.absoluteFilePath(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                            QDirIterator::Subdirectories);
            QStringList sub;
            while (it.hasNext()) {
                it.next();
                sub << base.relativeFilePath(it.filePath());
            }
            sub.sort();
            out += sub;
        }
    }
    return out;
}

int mapLevel(int level, int lo, int hi, int def)
{
    if (level < 0)
        return def;
    level = qMin(level, 9);
    return lo + (level * (hi - lo) + 4) / 9;
}

QString safeEntryPath(const QString &raw)
{
    QString p = raw;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return normalizeEntryPath(p);
}

QString humanSize(qint64 bytes)
{
    return QString::number(bytes);
}

} // namespace qa::special
