// SPDX-License-Identifier: LGPL-3.0-or-later
#include "job.h"
#include "formatting.h"
#include <QLocale>
#include <QMetaObject>
#include <QMutexLocker>
#include <QPointer>
#include <QThreadPool>

using namespace qa;

Job::Job(const QString &kind, const QString &title, QObject *parent)
    : QObject(parent)
    , m_kind(kind)
    , m_title(title)
{
    m_interaction.askPassword = [this](const QString &name, bool retry) { return askPassword(name, retry); };
    m_interaction.askConflict = [this](const ConflictInfo &info) { return askConflict(info); };
    m_poll.setInterval(120);
    connect(&m_poll, &QTimer::timeout, this, &Job::progressChanged);
}

Job::~Job()
{
    // A job is only deleted after its worker finished (AppController keeps
    // running jobs alive), but be defensive: unblock a waiting worker.
    cancel();
}

void Job::start(Work work, std::function<void(Job *, const Result &)> onFinished)
{
    m_onFinished = std::move(onFinished);
    m_state = QStringLiteral("running");
    m_clock.start();
    m_poll.start();
    emit stateChanged();
    QPointer<Job> self(this);
    QThreadPool::globalInstance()->start([this, self, work = std::move(work)] {
        Result r;
        try {
            r = work(m_ctx, m_interaction);
        } catch (const std::exception &e) {
            r = Result::failure(Status::Failed, QString::fromUtf8(e.what()));
        }
        QMetaObject::invokeMethod(this, [this, r] { finish(r); }, Qt::QueuedConnection);
    });
}

void Job::finish(const Result &result)
{
    {
        QMutexLocker lock(&m_promptMutex);
        m_workerDone = true;
        m_prompt.clear();
        m_promptData.clear();
    }
    m_poll.stop();
    m_result = result;
    if (m_result.ok())
        m_state = QStringLiteral("succeeded");
    else if (m_result.status == Status::Cancelled)
        m_state = QStringLiteral("cancelled");
    else
        m_state = QStringLiteral("failed");
    if (m_result.details.isEmpty() && !m_result.ok())
        m_result.details = m_ctx.logTail(30).join(QLatin1Char('\n'));
    if (m_onFinished)
        m_onFinished(this, m_result);
    emit promptChanged();
    emit progressChanged();
    emit stateChanged();
    emit finished(m_result.ok());
}

QString Job::phase() const { return m_ctx.phase(); }

double Job::fraction() const
{
    if (m_state == QLatin1String("succeeded"))
        return 1.0;
    return m_ctx.fraction();
}

QString Job::currentItem() const { return m_ctx.currentItem(); }

QString Job::rateText() const
{
    const qint64 ms = m_clock.isValid() ? m_clock.elapsed() : 0;
    const qint64 done = m_ctx.bytesDone();
    if (ms < 800 || done <= 0)
        return {};
    return fmt::size(qint64(double(done) * 1000.0 / double(ms))) + QStringLiteral("/s");
}

QString Job::elapsedText() const
{
    if (!m_clock.isValid())
        return {};
    return fmt::duration(m_clock.elapsed() / 1000);
}

QString Job::details() const { return m_result.details; }

QString Job::prompt() const
{
    QMutexLocker lock(&m_promptMutex);
    return m_prompt;
}

QVariantMap Job::promptData() const
{
    QMutexLocker lock(&m_promptMutex);
    return m_promptData;
}

void Job::setResultPath(const QString &path)
{
    m_resultPath = path;
    emit stateChanged();
}

void Job::cancel()
{
    m_ctx.cancel();
    QMutexLocker lock(&m_promptMutex);
    if (!m_prompt.isEmpty()) {
        m_hasAnswer = true;
        m_answerAccepted = false;
        m_answer = QStringLiteral("cancel");
        m_prompt.clear();
        m_promptData.clear();
        m_answered.wakeAll();
        QMetaObject::invokeMethod(this, [this] { emit promptChanged(); }, Qt::QueuedConnection);
    }
}

void Job::raisePrompt(const QString &kind, const QVariantMap &data)
{
    // worker thread, m_promptMutex held by caller
    m_prompt = kind;
    m_promptData = data;
    m_hasAnswer = false;
    QMetaObject::invokeMethod(this, [this] { emit promptChanged(); }, Qt::QueuedConnection);
}

std::optional<QString> Job::askPassword(const QString &archiveName, bool retry)
{
    QMutexLocker lock(&m_promptMutex);
    if (m_ctx.isCancelled())
        return std::nullopt;
    raisePrompt(QStringLiteral("password"), { { QStringLiteral("archive"), archiveName },
                                              { QStringLiteral("retry"), retry } });
    while (!m_hasAnswer)
        m_answered.wait(&m_promptMutex);
    m_prompt.clear();
    m_promptData.clear();
    if (!m_answerAccepted || m_ctx.isCancelled())
        return std::nullopt;
    return m_answer;
}

ConflictChoice Job::askConflict(const ConflictInfo &info)
{
    QMutexLocker lock(&m_promptMutex);
    if (m_ctx.isCancelled())
        return ConflictChoice::Cancel;
    const QLocale locale;
    raisePrompt(QStringLiteral("conflict"), {
        { QStringLiteral("path"), info.relativePath },
        { QStringLiteral("existingPath"), info.existingPath },
        { QStringLiteral("existingIsDir"), info.existingIsDir },
        { QStringLiteral("existingSize"), info.existingIsDir ? QString() : fmt::size(info.existingSize) },
        { QStringLiteral("existingModified"), fmt::dateTime(info.existingModified) },
        { QStringLiteral("incomingIsDir"), info.incomingIsDir },
        { QStringLiteral("incomingSize"), info.incomingIsDir ? QString() : fmt::size(info.incomingSize) },
        { QStringLiteral("incomingModified"), fmt::dateTime(info.incomingModified) },
        { QStringLiteral("incomingNewer"), info.incomingModified > info.existingModified },
    });
    while (!m_hasAnswer)
        m_answered.wait(&m_promptMutex);
    m_prompt.clear();
    m_promptData.clear();
    static const QHash<QString, ConflictChoice> choices {
        { QStringLiteral("overwrite"), ConflictChoice::Overwrite },
        { QStringLiteral("skip"), ConflictChoice::Skip },
        { QStringLiteral("rename"), ConflictChoice::Rename },
        { QStringLiteral("overwrite-all"), ConflictChoice::OverwriteAll },
        { QStringLiteral("skip-all"), ConflictChoice::SkipAll },
        { QStringLiteral("rename-all"), ConflictChoice::RenameAll },
    };
    return choices.value(m_answer, ConflictChoice::Cancel);
}

void Job::answerPassword(const QString &password, bool accepted)
{
    QMutexLocker lock(&m_promptMutex);
    if (m_prompt != QLatin1String("password"))
        return;
    m_answer = password;
    m_answerAccepted = accepted;
    m_hasAnswer = true;
    // AGENT-GUARD: clear now, not when the worker wakes, so a late
    // promptChanged cannot make the UI answer this prompt twice.
    m_prompt.clear();
    m_promptData.clear();
    m_answered.wakeAll();
    QMetaObject::invokeMethod(this, [this] { emit promptChanged(); }, Qt::QueuedConnection);
}

void Job::answerConflict(const QString &choice)
{
    QMutexLocker lock(&m_promptMutex);
    if (m_prompt != QLatin1String("conflict"))
        return;
    m_answer = choice;
    m_answerAccepted = true;
    m_hasAnswer = true;
    m_prompt.clear();
    m_promptData.clear();
    m_answered.wakeAll();
    QMetaObject::invokeMethod(this, [this] { emit promptChanged(); }, Qt::QueuedConnection);
}
