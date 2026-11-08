// SPDX-License-Identifier: LGPL-3.0-or-later
#include "operation_context.h"
#include <QMutexLocker>
#include <algorithm>

namespace qa {

void OperationContext::setBytes(qint64 done, qint64 total)
{
    m_bytesDone.store(done);
    m_bytesTotal.store(total);
    if (total > 0)
        m_fraction.store(std::clamp(double(done) / double(total), 0.0, 1.0));
    notify();
}

void OperationContext::setFraction(double fraction)
{
    fraction = std::clamp(fraction, 0.0, 1.0);
    double current = m_fraction.load();
    if (fraction > current)
        m_fraction.store(fraction);
    notify();
}

void OperationContext::setCurrentItem(const QString &item)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_item == item)
            return;
        m_item = item;
    }
    notify();
}

void OperationContext::setPhase(const QString &phase)
{
    {
        QMutexLocker lock(&m_mutex);
        m_phase = phase;
    }
    m_fraction.store(-1.0);
    m_bytesDone.store(0);
    m_bytesTotal.store(0);
    notify();
}

double OperationContext::fraction() const { return m_fraction.load(); }

QString OperationContext::currentItem() const
{
    QMutexLocker lock(&m_mutex);
    return m_item;
}

QString OperationContext::phase() const
{
    QMutexLocker lock(&m_mutex);
    return m_phase;
}

void OperationContext::log(const QString &line)
{
    QMutexLocker lock(&m_mutex);
    m_log.append(line);
    if (m_log.size() > 400)
        m_log.erase(m_log.begin(), m_log.begin() + (m_log.size() - 400));
}

QStringList OperationContext::logTail(int lines) const
{
    QMutexLocker lock(&m_mutex);
    if (m_log.size() <= lines)
        return m_log;
    return m_log.mid(m_log.size() - lines);
}

} // namespace qa
