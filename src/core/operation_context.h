// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Thread-safe progress/cancellation channel between a worker thread running
// an engine and whoever watches it (a Job in the app, or a test).
// AGENT-CONTRACT: engines call isCancelled() often (at least once per entry
// and once per ~100 ms of tool output) and return Status::Cancelled promptly,
// killing any child process they started. Progress is reported either in
// bytes (setBytes) or as a fraction (setFraction) — whichever the backend
// knows; the watcher displays fraction() either way.
#include <QMutex>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>

namespace qa {

class OperationContext {
public:
    OperationContext() = default;
    OperationContext(const OperationContext &) = delete;
    OperationContext &operator=(const OperationContext &) = delete;

    // Cancellation
    void cancel() { m_cancelled.store(true); }
    bool isCancelled() const { return m_cancelled.load(); }

    // Progress
    void setBytes(qint64 done, qint64 total);       // total <= 0: unknown
    void setFraction(double fraction);              // 0..1, clamped, monotonic per phase
    void setCurrentItem(const QString &item);       // entry or file being processed
    void setPhase(const QString &phase);            // "Reading", "Extracting", "Compressing", "Moving files"; resets fraction
    double fraction() const;                        // -1 when unknown
    qint64 bytesDone() const { return m_bytesDone.load(); }
    qint64 bytesTotal() const { return m_bytesTotal.load(); }
    QString currentItem() const;
    QString phase() const;

    // Tool output and diagnostics (bounded; keeps the last ~400 lines)
    void log(const QString &line);
    QStringList logTail(int lines = 40) const;

    // Optional observer, called from the worker thread on every change
    // (throttling is the observer's job).
    void setObserver(std::function<void()> observer) { m_observer = std::move(observer); }

private:
    void notify() { if (m_observer) m_observer(); }
    std::atomic_bool m_cancelled { false };
    std::atomic<qint64> m_bytesDone { 0 };
    std::atomic<qint64> m_bytesTotal { 0 };
    std::atomic<double> m_fraction { -1.0 };
    mutable QMutex m_mutex;
    QString m_item;
    QString m_phase;
    QStringList m_log;
    std::function<void()> m_observer;
};

} // namespace qa
