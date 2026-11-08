// SPDX-License-Identifier: LGPL-3.0-or-later
// Option mapping for `7zz a`, staging of sources, temp names and volume files.
#include "sevenzip_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <unistd.h>

namespace qa::sz {

AddPlan::AddPlan() = default;
AddPlan::~AddPlan() = default;

QStringList compressionArgs(const QString &type, const CompressionOptions &o, QStringList &warnings)
{
    QStringList a;
    const bool is7z = type == QLatin1String("7z"), isZip = type == QLatin1String("zip");
    const bool isWim = type == QLatin1String("wim"), isTar = type == QLatin1String("tar");
    const bool stream = type == QLatin1String("gzip") || type == QLatin1String("bzip2") || type == QLatin1String("xz");
    if (isWim) {
        // AGENT-NOTE: 7zz can read LZX/XPRESS WIMs but only writes them stored ("Copy").
        if (o.level > 0 || !o.method.isEmpty())
            warnings << QStringLiteral("This 7-Zip cannot compress WIM images; the image was stored without compression.");
    } else if (o.level >= 0 && !isTar) {
        a << QStringLiteral("-mx=%1").arg(qMin(o.level, 9));
    }
    if (!o.method.isEmpty() && !isWim && !isTar && !stream) {
        static const QHash<QString, QString> sevenMethods {
            { QStringLiteral("lzma2"), QStringLiteral("LZMA2") }, { QStringLiteral("lzma"), QStringLiteral("LZMA") },
            { QStringLiteral("ppmd"), QStringLiteral("PPMd") }, { QStringLiteral("bzip2"), QStringLiteral("BZip2") },
            { QStringLiteral("deflate"), QStringLiteral("Deflate") },
            { QStringLiteral("deflate64"), QStringLiteral("Deflate64") } };
        const QString m = sevenMethods.value(o.method.toLower());
        const bool ok = !m.isEmpty() && !(is7z && m == QLatin1String("Deflate64"));
        if (!ok)
            warnings << QStringLiteral("Compression method \"%1\" is not available; the default was used.").arg(o.method);
        else
            a << (is7z ? QStringLiteral("-m0=") + m : QStringLiteral("-mm=") + m);
    }
    if (is7z)
        a << (o.solid ? QStringLiteral("-ms=on") : QStringLiteral("-ms=off"));
    if (o.threads > 0 && (is7z || isZip || type == QLatin1String("bzip2") || type == QLatin1String("xz")))
        a << QStringLiteral("-mmt=%1").arg(o.threads);
    if (!o.password.isEmpty()) {
        a << QStringLiteral("-p") + o.password;     // AGENT-NOTE: `a` cannot read the password from stdin
        if (is7z && o.encryptHeaders)
            a << QStringLiteral("-mhe=on");
        else if (o.encryptHeaders)
            warnings << QStringLiteral("File names can only be encrypted in 7z archives.");
        if (isZip)
            a << (o.encryptionMethod.compare(QLatin1String("zipcrypto"), Qt::CaseInsensitive) == 0
                      ? QStringLiteral("-mem=ZipCrypto") : QStringLiteral("-mem=AES256"));
    }
    if (o.volumeSize > 0) {
        if (stream)
            warnings << QStringLiteral("Single-file compressed formats cannot be split into volumes.");
        else
            a << QStringLiteral("-v%1b").arg(o.volumeSize);
    }
    if (!o.comment.isEmpty())
        warnings << QStringLiteral("This 7-Zip cannot set archive comments; the comment was dropped.");
    if (o.storeSymlinks && !stream)
        a << QStringLiteral("-snl");
    return a;
}

// ---- temp names and volumes -------------------------------------------------------

QString tempSibling(const QString &target)
{
    const QFileInfo fi(target);
    return fi.absolutePath() + QStringLiteral("/.qa-%1-%2-%3.tmp")
        .arg(fi.fileName()).arg(::getpid()).arg(QRandomGenerator::global()->generate(), 0, 16);
}

namespace {

QStringList volumeParts(const QString &tmpBase)
{
    const QFileInfo fi(tmpBase);
    static const QRegularExpression num(QStringLiteral("^\\.\\d{3,}$"));
    QStringList parts;
    const QStringList names = QDir(fi.absolutePath()).entryList(QDir::Files | QDir::Hidden, QDir::Name);
    for (const QString &n : names)
        if (n.startsWith(fi.fileName()) && num.match(n.mid(fi.fileName().size())).hasMatch())
            parts << n;
    return parts;
}

} // namespace

bool renameVolumes(const QString &tmpBase, const QString &target)
{
    const QFileInfo tmp(tmpBase), dst(target);
    const QStringList parts = volumeParts(tmpBase);
    if (parts.isEmpty())
        return false;
    QStringList done;
    for (const QString &p : parts) {
        const QString to = dst.absoluteFilePath() + p.mid(tmp.fileName().size());
        if (!QFile::rename(tmp.absolutePath() + QLatin1Char('/') + p, to)) {
            for (const QString &d : std::as_const(done))
                QFile::remove(dst.absoluteFilePath() + d.mid(tmp.fileName().size()));
            return false;
        }
        done << p;
    }
    return true;
}

void removeVolumes(const QString &tmpBase)
{
    const QFileInfo fi(tmpBase);
    for (const QString &p : volumeParts(tmpBase))
        QFile::remove(fi.absolutePath() + QLatin1Char('/') + p);
    QFile::remove(tmpBase);
}

// ---- staging --------------------------------------------------------------------

namespace {

bool copyInto(const QString &program, const QString &src, const QString &dest, OperationContext &ctx)
{
    for (const QString &mode : { QStringLiteral("--link"), QStringLiteral("--reflink=auto") }) {
        ProcessSpec spec;
        spec.program = program;
        spec.args = { QStringLiteral("-a"), mode, QStringLiteral("--"), src, dest };
        spec.captureStdout = false;
        const ProcessResult r = runProcess(spec, ctx);
        if (r.cancelled)
            return false;
        if (r.ok())
            return true;
        QFileInfo di(dest);
        if (di.isSymLink() || di.isFile())
            QFile::remove(dest);
        else if (di.isDir())
            QDir(dest).removeRecursively();
    }
    return false;
}

QString topComponent(const QString &path)
{
    const qsizetype i = path.indexOf(QLatin1Char('/'));
    return i < 0 ? path : path.left(i);
}

} // namespace

std::unique_ptr<AddPlan> planAdds(const QList<SourceItem> &items, const QStringList &emptyFolders,
                                  const QString &stageParent, OperationContext &ctx)
{
    auto plan = std::make_unique<AddPlan>();
    bool direct = emptyFolders.isEmpty() && !items.isEmpty();
    QString parent;
    QSet<QString> seen;
    for (const SourceItem &it : items) {
        const QFileInfo fi(it.sourcePath);
        const QString arch = normalizeEntryPath(it.archivePath);
        if (!isSafeRelativePath(arch)) {
            plan->error = Result::failure(Status::Failed, QStringLiteral("Unsafe archive path: %1").arg(it.archivePath));
            return plan;
        }
        if (!fi.exists() && !fi.isSymLink()) {
            plan->error = Result::failure(Status::NotFound, QStringLiteral("Source not found: %1").arg(it.sourcePath));
            return plan;
        }
        const QString name = fi.fileName();
        if (arch != name || seen.contains(name) || (!parent.isEmpty() && parent != fi.absolutePath()))
            direct = false;
        seen.insert(name);
        parent = fi.absolutePath();
    }
    if (direct) {
        plan->cwd = parent;
        plan->names = QStringList(seen.cbegin(), seen.cend());
        plan->names.sort();
        return plan;
    }
    // Staging mode: mirror the archive layout with hard links (or copies).
    const QString cp = findProgram({ QStringLiteral("cp") });
    if (cp.isEmpty()) {
        plan->error = Result::failure(Status::ToolMissing, QStringLiteral("cp is needed to stage files."));
        return plan;
    }
    plan->stage = std::make_unique<QTemporaryDir>(stageParent + QStringLiteral("/.qa-stage-XXXXXX"));
    if (!plan->stage->isValid()) {
        plan->error = Result::failure(Status::Failed, QStringLiteral("Cannot create a staging folder next to the archive."));
        return plan;
    }
    const QString root = plan->stage->path();
    QSet<QString> tops;
    ctx.setPhase(QStringLiteral("Preparing files"));
    for (const QString &folder : emptyFolders) {
        const QString f = normalizeEntryPath(folder);
        if (!isSafeRelativePath(f) || !QDir().mkpath(root + QLatin1Char('/') + f)) {
            plan->error = Result::failure(Status::Failed, QStringLiteral("Cannot create folder %1").arg(folder));
            return plan;
        }
        tops.insert(topComponent(f));
    }
    for (const SourceItem &it : items) {
        const QString arch = normalizeEntryPath(it.archivePath);
        const QString dest = root + QLatin1Char('/') + arch;
        QDir().mkpath(QFileInfo(dest).absolutePath());
        const QFileInfo di(dest);
        if (di.isSymLink() || di.isFile())
            QFile::remove(dest);
        else if (di.isDir())
            QDir(dest).removeRecursively();
        if (ctx.isCancelled() || !copyInto(cp, QFileInfo(it.sourcePath).absoluteFilePath(), dest, ctx)) {
            plan->error = ctx.isCancelled() ? Result::failure(Status::Cancelled, QStringLiteral("Cancelled."))
                : Result::failure(Status::Failed, QStringLiteral("Cannot stage %1").arg(it.sourcePath));
            return plan;
        }
        tops.insert(topComponent(arch));
    }
    plan->cwd = root;
    plan->names = QStringList(tops.cbegin(), tops.cend());
    plan->names.sort();
    return plan;
}

} // namespace qa::sz
