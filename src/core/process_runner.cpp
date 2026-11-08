// SPDX-License-Identifier: LGPL-3.0-or-later
#include "process_runner.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

namespace qa {

QProcessEnvironment ProcessSpec::defaultEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    env.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    env.remove(QStringLiteral("LANGUAGE"));
    env.insert(QStringLiteral("TERM"), QStringLiteral("dumb"));
    env.remove(QStringLiteral("GZIP"));
    env.remove(QStringLiteral("XZ_OPT"));
    env.remove(QStringLiteral("ZSTD_CLEVEL"));
    return env;
}

namespace {

// Splits on \n, \r and \b; keeps the unterminated remainder in `buffer`.
void drain(QByteArray &buffer, const QByteArray &chunk, bool fromStderr,
           const std::function<void(const QString &, bool)> &onLine)
{
    buffer.append(chunk);
    qsizetype start = 0;
    for (qsizetype i = 0; i < buffer.size(); ++i) {
        const char c = buffer.at(i);
        if (c == '\n' || c == '\r' || c == '\b') {
            if (i > start && onLine) {
                const QString line = QString::fromUtf8(buffer.constData() + start, i - start);
                if (!line.trimmed().isEmpty())
                    onLine(line, fromStderr);
            }
            start = i + 1;
        }
    }
    buffer.remove(0, start);
}

void flushRemainder(QByteArray &buffer, bool fromStderr,
                    const std::function<void(const QString &, bool)> &onLine)
{
    if (!buffer.isEmpty() && onLine) {
        const QString line = QString::fromUtf8(buffer);
        if (!line.trimmed().isEmpty())
            onLine(line, fromStderr);
    }
    buffer.clear();
}

void appendBounded(QByteArray &target, const QByteArray &chunk, qint64 max)
{
    if (target.size() + chunk.size() <= max)
        target.append(chunk);
    else if (target.size() < max)
        target.append(chunk.left(max - target.size()));
}

} // namespace

QString ProcessResult::tail(int lines) const
{
    QStringList all = QString::fromUtf8(stderrData).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QStringList out = QString::fromUtf8(stdoutData.right(64 * 1024)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    all += out;
    if (!errorString.isEmpty())
        all.prepend(errorString);
    if (all.size() > lines)
        all = all.mid(all.size() - lines);
    return all.join(QLatin1Char('\n'));
}

ProcessResult runProcess(const ProcessSpec &spec, OperationContext &ctx)
{
    ProcessResult result;
    if (ctx.isCancelled()) {
        result.cancelled = true;
        return result;
    }
    QProcess process;
    process.setProgram(spec.program);
    process.setArguments(spec.args);
    process.setProcessEnvironment(spec.environment);
    if (!spec.workingDirectory.isEmpty())
        process.setWorkingDirectory(spec.workingDirectory);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    ctx.log(QStringLiteral("$ %1 %2").arg(QFileInfo(spec.program).fileName(), spec.args.join(QLatin1Char(' '))));
    process.start(QIODevice::ReadWrite);
    if (!process.waitForStarted(15000)) {
        result.errorString = process.errorString();
        return result;
    }
    result.started = true;
    if (!spec.stdinData.isEmpty())
        process.write(spec.stdinData);
    process.closeWriteChannel();

    QByteArray outBuffer, errBuffer;
    QElapsedTimer clock;
    clock.start();
    auto pump = [&] {
        const QByteArray out = process.readAllStandardOutput();
        if (!out.isEmpty()) {
            if (spec.captureStdout)
                appendBounded(result.stdoutData, out, spec.maxCapture);
            drain(outBuffer, out, false, spec.onLine);
        }
        const QByteArray err = process.readAllStandardError();
        if (!err.isEmpty()) {
            if (spec.captureStderr)
                appendBounded(result.stderrData, err, spec.maxCapture);
            drain(errBuffer, err, true, spec.onLine);
        }
    };
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(50);
        pump();
        if (ctx.isCancelled()) {
            result.cancelled = true;
            break;
        }
        if (spec.timeoutMs >= 0 && clock.elapsed() > spec.timeoutMs) {
            result.timedOut = true;
            break;
        }
    }
    if (result.cancelled || result.timedOut) {
        process.terminate();
        if (!process.waitForFinished(1500)) {
            process.kill();
            process.waitForFinished(3000);
        }
        pump();
        return result;
    }
    process.waitForFinished(-1);
    pump();
    flushRemainder(outBuffer, false, spec.onLine);
    flushRemainder(errBuffer, true, spec.onLine);
    result.crashed = process.exitStatus() == QProcess::CrashExit;
    result.exitCode = process.exitCode();
    if (result.crashed)
        result.errorString = process.errorString();
    return result;
}

QString findProgram(const QStringList &candidates)
{
    for (const QString &name : candidates) {
        QString key = QStringLiteral("QINDAARCHIVE_TOOL_") + name.toUpper();
        key.replace(QLatin1Char('-'), QLatin1Char('_'));
        const QString overridePath = qEnvironmentVariable(key.toLatin1().constData());
        if (!overridePath.isEmpty()) {
            if (overridePath == QLatin1String("none"))
                continue;  // tests: pretend the tool is missing
            if (QFileInfo(overridePath).isExecutable())
                return overridePath;
        }
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

TempListFile::TempListFile(const QStringList &lines)
{
    QTemporaryFile file(QDir::tempPath() + QStringLiteral("/qindaarchive-list-XXXXXX.txt"));
    file.setAutoRemove(false);
    if (!file.open())
        return;
    for (const QString &line : lines) {
        file.write(line.toUtf8());
        file.write("\n");
    }
    file.close();
    m_path = file.fileName();
}

TempListFile::~TempListFile()
{
    if (!m_path.isEmpty())
        QFile::remove(m_path);
}

} // namespace qa
