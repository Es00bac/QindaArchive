// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// One background operation with progress, cancel and blocking prompts.
// AGENT-CONTRACT: the worker runs on QThreadPool; Interaction callbacks
// block the worker on m_answered until QML calls answerPassword() /
// answerConflict() (or cancel()). `finished` and the onFinished callback
// fire on the GUI thread, after which results written by the worker are
// safe to read.
#include "archive_service.h"
#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <QWaitCondition>
#include <functional>
#include <memory>

class Job : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString kind READ kind CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool succeeded READ succeeded NOTIFY stateChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY progressChanged)
    Q_PROPERTY(double fraction READ fraction NOTIFY progressChanged)
    Q_PROPERTY(QString currentItem READ currentItem NOTIFY progressChanged)
    Q_PROPERTY(QString rateText READ rateText NOTIFY progressChanged)
    Q_PROPERTY(QString elapsedText READ elapsedText NOTIFY progressChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(QString details READ details NOTIFY stateChanged)
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY stateChanged)
    Q_PROPERTY(QString prompt READ prompt NOTIFY promptChanged)          // "", "password", "conflict"
    Q_PROPERTY(QVariantMap promptData READ promptData NOTIFY promptChanged)
    Q_PROPERTY(QString resultPath READ resultPath NOTIFY stateChanged)   // folder/archive to open afterwards
public:
    using Work = std::function<qa::Result(qa::OperationContext &, const qa::Interaction &)>;
    Job(const QString &kind, const QString &title, QObject *parent = nullptr);
    ~Job() override;

    void start(Work work, std::function<void(Job *, const qa::Result &)> onFinished = {});

    QString title() const { return m_title; }
    QString kind() const { return m_kind; }
    QString state() const { return m_state; }
    bool running() const { return m_state == QLatin1String("running"); }
    bool succeeded() const { return m_state == QLatin1String("succeeded"); }
    QString phase() const;
    double fraction() const;
    QString currentItem() const;
    QString rateText() const;
    QString elapsedText() const;
    QString message() const { return m_result.message; }
    QString details() const;
    QStringList warnings() const { return m_result.warnings; }
    QString prompt() const;
    QVariantMap promptData() const;
    QString resultPath() const { return m_resultPath; }
    void setResultPath(const QString &path);
    qa::Result result() const { return m_result; }
    qa::OperationContext &context() { return m_ctx; }

    Q_INVOKABLE void cancel();
    Q_INVOKABLE void answerPassword(const QString &password, bool accepted);
    // "overwrite", "skip", "rename", "overwrite-all", "skip-all", "rename-all", "cancel"
    Q_INVOKABLE void answerConflict(const QString &choice);

signals:
    void stateChanged();
    void progressChanged();
    void promptChanged();
    void finished(bool ok);

private:
    std::optional<QString> askPassword(const QString &archiveName, bool retry);
    qa::ConflictChoice askConflict(const qa::ConflictInfo &info);
    void raisePrompt(const QString &kind, const QVariantMap &data);
    void finish(const qa::Result &result);

    QString m_kind;
    QString m_title;
    QString m_state = QStringLiteral("idle");
    QString m_resultPath;
    qa::Result m_result;
    qa::OperationContext m_ctx;
    qa::Interaction m_interaction;
    QTimer m_poll;
    QElapsedTimer m_clock;
    std::function<void(Job *, const qa::Result &)> m_onFinished;

    // prompt hand-off (worker <-> GUI)
    mutable QMutex m_promptMutex;
    QWaitCondition m_answered;
    QString m_prompt;
    QVariantMap m_promptData;
    bool m_hasAnswer = false;
    bool m_answerAccepted = false;
    QString m_answer;
    bool m_workerDone = false;
};
