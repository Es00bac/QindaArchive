// SPDX-License-Identifier: LGPL-3.0-or-later
// Parsing `7zz l -slt` output, running the tool and mapping its results.
#include "sevenzip_internal.h"
#include "../path_safety.h"
#include <QRegularExpression>

namespace qa::sz {

QString dummyPassword() { return QStringLiteral("QA-no-password-given"); }

// ---- attributes --------------------------------------------------------------

namespace {

bool looksLikeUnixMode(const QString &t)
{
    if (t.size() != 10 || !QStringLiteral("-dlcbps").contains(t.at(0)))
        return false;
    for (int i = 1; i < 10; ++i)
        if (!QStringLiteral("rwxsStT-").contains(t.at(i)))
            return false;
    return true;
}

quint32 modeFromString(const QString &t)
{
    quint32 m = 0;
    switch (t.at(0).toLatin1()) {
    case 'd': m = 040000; break;
    case 'l': m = 0120000; break;
    case 'c': m = 020000; break;
    case 'b': m = 060000; break;
    case 'p': m = 010000; break;
    case 's': m = 0140000; break;
    default: m = 0100000; break;
    }
    static const quint32 bits[3][3] = { { 0400, 0200, 0100 }, { 040, 020, 010 }, { 04, 02, 01 } };
    for (int who = 0; who < 3; ++who) {
        const QChar r = t.at(1 + who * 3), w = t.at(2 + who * 3), x = t.at(3 + who * 3);
        if (r == QLatin1Char('r')) m |= bits[who][0];
        if (w == QLatin1Char('w')) m |= bits[who][1];
        if (x == QLatin1Char('x') || x == QLatin1Char('s') || x == QLatin1Char('t')) m |= bits[who][2];
        if (who == 0 && (x == QLatin1Char('s') || x == QLatin1Char('S'))) m |= 04000;
        if (who == 1 && (x == QLatin1Char('s') || x == QLatin1Char('S'))) m |= 02000;
        if (who == 2 && (x == QLatin1Char('t') || x == QLatin1Char('T'))) m |= 01000;
    }
    return m;
}

} // namespace

void applyAttributes(ArchiveEntry &e, const QString &attr)
{
    QString dos;
    for (const QString &tok : attr.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (looksLikeUnixMode(tok)) {
            e.mode = modeFromString(tok);
            if (tok.at(0) == QLatin1Char('d')) e.isDir = true;
            if (tok.at(0) == QLatin1Char('l')) e.isSymlink = true;
        } else {
            dos += tok;
        }
    }
    if (dos.contains(QLatin1Char('D')))
        e.isDir = true;
    e.attributes = dos;
}

// ---- listing ------------------------------------------------------------------

namespace {

QDateTime parseTime(const QString &v)
{
    if (v.size() < 19)
        return {};
    // 7-Zip prints local time.
    return QDateTime::fromString(v.left(19), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

qint64 parseSize(const QString &v)
{
    bool ok = false;
    const qint64 n = v.toLongLong(&ok);
    return ok ? n : -1;
}

void flushEntry(ArchiveEntry &e, bool &open, ArchiveListing &out, int &counter, const QString &fallback)
{
    if (!open)
        return;
    open = false;
    // Single-stream formats (xz, bz2) list their one entry without a name.
    e.path = normalizeEntryPath(e.path.isEmpty() ? fallback : e.path);
    if (e.path.isEmpty()) {
        e = {};
        return;
    }
    e.index = counter++;
    if (e.isDir)
        e.size = e.size > 0 ? e.size : 0;
    out.entries << e;
    e = {};
}

void applyEntryKey(ArchiveEntry &e, const QString &k, const QString &v)
{
    if (k == QLatin1String("Path")) e.path = v;
    else if (k == QLatin1String("Folder")) { if (v == QLatin1String("+")) e.isDir = true; }
    else if (k == QLatin1String("Size")) e.size = parseSize(v);
    else if (k == QLatin1String("Packed Size")) e.packedSize = parseSize(v);
    else if (k == QLatin1String("Modified")) e.modified = parseTime(v);
    else if (k == QLatin1String("Attributes") || k == QLatin1String("Mode")) applyAttributes(e, v);
    else if (k == QLatin1String("Encrypted")) e.encrypted = (v == QLatin1String("+"));
    else if (k == QLatin1String("Method")) e.method = v;
    else if (k == QLatin1String("CRC")) e.crc = v;
    else if (k == QLatin1String("Comment")) e.comment = v;
    else if (k == QLatin1String("User")) e.user = v;
    else if (k == QLatin1String("Group")) e.group = v;
    else if (k == QLatin1String("Symbolic Link") && !v.isEmpty()) { e.isSymlink = true; e.linkTarget = v; }
    else if (k == QLatin1String("Hard Link") && !v.isEmpty()) { e.isHardlink = true; e.linkTarget = v; }
}

void applyHeader(ArchiveInfo &info, const QMap<QString, QString> &h, const QStringList &types)
{
    QStringList real;
    for (const QString &t : types)
        if (t != QLatin1String("Split"))
            real << t;
    info.formatName = real.isEmpty() ? (types.isEmpty() ? QString() : types.last()) : real.last();
    info.engineId = QStringLiteral("7zip");
    info.solid = h.value(QStringLiteral("Solid")) == QLatin1String("+");
    info.multiVolume = types.contains(QLatin1String("Split"))
        || h.value(QStringLiteral("Multivolume")) == QLatin1String("+")
        || h.value(QStringLiteral("Volumes")).toInt() > 1;
    info.comment = h.value(QStringLiteral("Comment"));
    info.method = h.value(QStringLiteral("Method"));
    info.physicalSize = h.contains(QStringLiteral("Total Physical Size"))
        ? parseSize(h.value(QStringLiteral("Total Physical Size")))
        : parseSize(h.value(QStringLiteral("Physical Size")));
    static const QSet<QString> consumed { QStringLiteral("Path"), QStringLiteral("Type"),
        QStringLiteral("Physical Size"), QStringLiteral("Total Physical Size"), QStringLiteral("Method"),
        QStringLiteral("Solid"), QStringLiteral("Comment"), QStringLiteral("Multivolume") };
    for (auto it = h.cbegin(); it != h.cend(); ++it)
        if (!consumed.contains(it.key()) && !it.value().isEmpty())
            info.extra.insert(it.key(), it.value());
    if (types.size() > 1)
        info.extra.insert(QStringLiteral("Types"), types.join(QStringLiteral(" > ")));
    bool offsetOk = false;
    const qint64 offset = h.value(QStringLiteral("Offset")).toLongLong(&offsetOk);
    info.isSfx = (offsetOk && offset > 0) || types.contains(QLatin1String("PE"));
}

} // namespace

bool parseListing(const QString &text, ArchiveListing &out, const QString &fallbackName)
{
    QMap<QString, QString> header;
    QStringList types;
    bool inEntries = false, sawHeader = false, open = false;
    ArchiveEntry cur;
    int counter = 0;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.endsWith(QLatin1Char('\r')) ? raw.chopped(1) : raw;
        if (!inEntries && line == QLatin1String("----------")) {
            inEntries = true;
            continue;
        }
        if (line.isEmpty()) {
            flushEntry(cur, open, out, counter, fallbackName);
            continue;
        }
        const qsizetype eq = line.indexOf(QLatin1String(" = "));
        const bool emptyValue = line.endsWith(QLatin1String(" =")) && eq < 0;
        if (eq < 0 && !emptyValue)
            continue;
        const QString key = eq >= 0 ? line.left(eq) : line.chopped(2);
        const QString value = eq >= 0 ? line.mid(eq + 3) : QString();
        if (inEntries) {
            if (key == QLatin1String("Path"))
                flushEntry(cur, open, out, counter, fallbackName);
            open = true;
            applyEntryKey(cur, key, value);
        } else if (key == QLatin1String("Type")) {
            types << value;
            sawHeader = true;
        } else if (sawHeader) {
            header.insert(key, value);
        }
    }
    flushEntry(cur, open, out, counter, fallbackName);
    if (!sawHeader)
        return false;
    applyHeader(out.info, header, types);
    for (const ArchiveEntry &e : std::as_const(out.entries))
        if (e.encrypted)
            out.info.encryptedEntries = true;
    return true;
}

// ---- running --------------------------------------------------------------------

RunOutput runSevenZip(const QStringList &args, const RunOptions &opt, OperationContext &ctx)
{
    RunOutput out;
    ProcessSpec spec;
    spec.program = toolInfo().program;
    spec.args = args;
    spec.workingDirectory = opt.cwd;
    spec.stdinData = opt.stdinData;
    spec.captureStdout = opt.captureStdout;
    spec.captureStderr = false;
    static const QRegularExpression percent(QStringLiteral("^\\s*(\\d+)%(.*)$"));
    static const QRegularExpression item(QStringLiteral("^(?:\\d+\\s+)?[-+U=R]\\s+(.+)$"));
    spec.onLine = [&](const QString &line, bool) {
        QString rest = line;
        const auto pm = percent.match(line);
        if (pm.hasMatch()) {
            if (opt.progress)
                ctx.setFraction(pm.captured(1).toInt() / 100.0);
            rest = pm.captured(2).trimmed();
            const auto im = item.match(rest);
            if (im.hasMatch() && opt.progress)
                ctx.setCurrentItem(im.captured(1));
            return;     // progress lines carry no diagnostics
        }
        static const QRegularExpression bare(QStringLiteral("^[-+U=R] (\\S.*)$"));
        const auto bm = bare.match(line);
        if (bm.hasMatch()) {
            if (opt.progress)
                ctx.setCurrentItem(bm.captured(1));
            return;
        }
        if (out.diag.size() < 400)
            out.diag << line;
        out.tail << line;
        if (out.tail.size() > 40)
            out.tail.removeFirst();
    };
    out.proc = runProcess(spec, ctx);
    if (opt.captureStdout)
        out.stdoutText = QString::fromUtf8(out.proc.stdoutData);
    return out;
}

void readPasswordArgs(const QString &password, QStringList &args, RunOptions &opt)
{
    // AGENT-NOTE: `-p` without a value means the EMPTY password; 7-Zip only
    // reads the password from stdin when no -p switch is present at all.
    if (password.isEmpty()) {
        args << QStringLiteral("-p") + dummyPassword();
    } else {
        opt.stdinData = password.toUtf8() + '\n';
    }
}

Result finishRun(const RunOutput &o, const QString &password)
{
    const ProcessResult &p = o.proc;
    const QString details = o.details();
    if (p.cancelled)
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    if (!p.started)
        return Result::failure(Status::ToolMissing, QStringLiteral("Could not start 7-Zip: %1").arg(p.errorString));
    if (p.timedOut)
        return Result::failure(Status::Failed, QStringLiteral("7-Zip timed out."), details);
    if (p.crashed)
        return Result::failure(Status::Failed, QStringLiteral("7-Zip crashed."), details);

    QStringList errors, warnings;
    QString blob;
    for (const QString &l : o.diag) {
        blob += l + QLatin1Char('\n');
        if (l.startsWith(QLatin1String("ERROR:")) || l.startsWith(QLatin1String("System ERROR")))
            errors << l;
        else if (l.startsWith(QLatin1String("WARNING:")))
            warnings << l;
    }
    auto has = [&](const char *s) { return blob.contains(QLatin1String(s), Qt::CaseInsensitive); };
    if (p.exitCode == 0 || p.exitCode == 1) {
        Result r;
        r.warnings = warnings;
        if (p.exitCode == 1 && warnings.isEmpty())
            r.warnings << QStringLiteral("7-Zip finished with warnings.");
        r.details = p.exitCode == 1 ? details : QString();
        return r;
    }
    if (p.exitCode == 255)
        return Result::failure(Status::Cancelled, QStringLiteral("Stopped by the user."), details);
    if (has("Wrong password") || has("Cannot open encrypted archive") || has("Data Error in encrypted file")
        || has("CRC Failed in encrypted file") || has("Enter password")) {
        return password.isEmpty()
            ? Result::failure(Status::PasswordRequired, QStringLiteral("A password is required."), details)
            : Result::failure(Status::WrongPassword, QStringLiteral("The password is wrong."), details);
    }
    if (has("Cannot open the file as") || has("Can not open the file as") || has("Unsupported Method")
        || has("Unsupported command") || has("is not supported archive"))
        return Result::failure(Status::Unsupported, QStringLiteral("7-Zip cannot handle this archive."), details);
    if (has("No such file or directory") && has("errno=2") && !has("Headers Error"))
        return Result::failure(Status::NotFound, QStringLiteral("A file or archive was not found."), details);
    if (has("No files to process"))
        return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries were found."), details);
    if (has("CRC Failed") || has("Data Error") || has("Headers Error") || has("Unexpected end of archive")
        || has("Unexpected end of data") || has("Is not archive"))
        return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (CRC or data error)."), details);
    if (p.exitCode == 8)
        return Result::failure(Status::Failed, QStringLiteral("7-Zip ran out of memory."), details);
    if (p.exitCode == 7)
        return Result::failure(Status::Failed, QStringLiteral("7-Zip rejected the command line."), details);
    const QString first = errors.isEmpty() ? QStringLiteral("7-Zip failed (exit code %1).").arg(p.exitCode) : errors.first();
    return Result::failure(Status::Failed, first, details);
}

} // namespace qa::sz
