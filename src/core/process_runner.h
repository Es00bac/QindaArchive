// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Runs an external archiver on the current (worker) thread with cancellation,
// live line callbacks and bounded capture. Every CLI engine goes through
// runProcess() so cancellation and locale handling stay uniform.
// AGENT-NOTE: tools such as 7-Zip redraw progress with '\b' and '\r'; the
// line splitter treats '\n', '\r' and '\b' runs all as line breaks, so a
// callback sees "  42% 3 + file.bin" as a line of its own.
#include "operation_context.h"
#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <functional>

namespace qa {

struct ProcessSpec {
    QString program;                 // absolute path (use findProgram)
    QStringList args;
    QString workingDirectory;        // empty = inherit
    QByteArray stdinData;            // written then stdin is closed
    QProcessEnvironment environment = defaultEnvironment();
    // Called for every complete line (without terminator) of stdout/stderr.
    std::function<void(const QString &line, bool fromStderr)> onLine;
    bool captureStdout = true;       // keep stdout bytes in ProcessResult (bounded by maxCapture)
    bool captureStderr = true;
    qint64 maxCapture = 256ll * 1024 * 1024;
    int timeoutMs = -1;              // -1 = no timeout

    // LC_ALL=C.UTF-8, LANG=C.UTF-8, TZ untouched, no TERM/colour.
    static QProcessEnvironment defaultEnvironment();
};

struct ProcessResult {
    bool started = false;
    bool cancelled = false;
    bool timedOut = false;
    bool crashed = false;
    int exitCode = -1;
    QByteArray stdoutData;
    QByteArray stderrData;
    QString errorString;             // QProcess error text when not started/crashed
    bool ok() const { return started && !cancelled && !timedOut && !crashed && exitCode == 0; }
    // Last lines of stderr+stdout for Result::details.
    QString tail(int lines = 30) const;
};

ProcessResult runProcess(const ProcessSpec &spec, OperationContext &ctx);

// First executable found on PATH among candidates, or empty. Honors
// QINDAARCHIVE_TOOL_<NAME>=/abs/path overrides (NAME upper-cased, '-' -> '_')
// so tests can point at fakes.
QString findProgram(const QStringList &candidates);

// Writes entries one per line (UTF-8, '\n') into a temporary list file that
// lives until the returned guard is destroyed. For tools that take @listfile.
class TempListFile {
public:
    explicit TempListFile(const QStringList &lines);
    ~TempListFile();
    TempListFile(const TempListFile &) = delete;
    TempListFile &operator=(const TempListFile &) = delete;
    QString path() const { return m_path; }
    bool isValid() const { return !m_path.isEmpty(); }
private:
    QString m_path;
};

} // namespace qa
