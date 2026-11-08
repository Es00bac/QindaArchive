// SPDX-License-Identifier: LGPL-3.0-or-later
#include "entry_model.h"
#include "format_registry.h"
#include "formatting.h"
#include "path_safety.h"
#include <QFileInfo>
#include <QMimeDatabase>
#include <algorithm>

EntryModel::EntryModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_collator.setNumericMode(true);
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
}

void EntryModel::setTree(const EntryTree *tree)
{
    beginResetModel();
    m_tree = tree;
    m_rows.clear();
    m_selected.clear();
    m_current = m_anchor = -1;
    m_searching = false;
    endResetModel();
    emit countChanged();
    emit currentRowChanged();
    notifySelection();
}

void EntryModel::showFolder(int node)
{
    beginResetModel();
    m_rows = m_tree && node >= 0 ? m_tree->node(node).children : QList<int>();
    m_searching = false;
    m_selected.clear();
    m_current = m_anchor = -1;
    resort();
    endResetModel();
    emit countChanged();
    emit currentRowChanged();
    notifySelection();
}

void EntryModel::showSearch(const QList<int> &nodes)
{
    beginResetModel();
    m_rows = nodes;
    m_searching = true;
    m_selected.clear();
    m_current = m_anchor = -1;
    resort();
    endResetModel();
    emit countChanged();
    emit currentRowChanged();
    notifySelection();
}

int EntryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QHash<int, QByteArray> EntryModel::roleNames() const
{
    return {
        { NameRole, "name" }, { PathRole, "path" }, { IsDirRole, "isDir" }, { SizeRole, "size" },
        { SizeTextRole, "sizeText" }, { PackedTextRole, "packedText" }, { RatioTextRole, "ratioText" },
        { ModifiedTextRole, "modifiedText" }, { TypeTextRole, "typeText" }, { IconRole, "iconName" },
        { EncryptedRole, "encrypted" }, { IsLinkRole, "isLink" }, { LinkTargetRole, "linkTarget" },
        { MethodRole, "method" }, { CrcRole, "crc" }, { ModeTextRole, "modeText" },
        { SelectedRole, "selected" }, { LocationRole, "location" },
    };
}

QString EntryModel::typeText(int node) const
{
    const EntryNode &n = m_tree->node(node);
    if (n.isDir)
        return QStringLiteral("Folder");
    const qa::ArchiveEntry *e = m_tree->entry(node);
    if (e && e->isSymlink)
        return QStringLiteral("Link");
    const QString suffix = QFileInfo(n.name).completeSuffix().toLower();
    auto it = m_typeCache.constFind(suffix);
    if (it == m_typeCache.cend()) {
        static const QMimeDatabase db;
        const QMimeType mime = db.mimeTypeForFile(n.name, QMimeDatabase::MatchExtension);
        QString icon = QStringLiteral("file");
        const QString name = mime.name();
        if (name.startsWith(QLatin1String("image/"))) icon = QStringLiteral("image");
        else if (name.startsWith(QLatin1String("audio/"))) icon = QStringLiteral("music");
        else if (name.startsWith(QLatin1String("video/"))) icon = QStringLiteral("video");
        else if (name.startsWith(QLatin1String("text/x-")) || name.contains(QLatin1String("script"))
                 || name.contains(QLatin1String("json")) || name.contains(QLatin1String("xml")))
            icon = QStringLiteral("code");
        else if (name.startsWith(QLatin1String("text/"))) icon = QStringLiteral("file-text");
        else if (!qa::FormatRegistry::instance().idForFileName(n.name).isEmpty()) icon = QStringLiteral("archive");
        else if (name == QLatin1String("application/pdf")) icon = QStringLiteral("book");
        else if (name.contains(QLatin1String("executable")) || name.contains(QLatin1String("sharedlib")))
            icon = QStringLiteral("cpu");
        const QString comment = mime.isDefault() ? (suffix.isEmpty() ? QStringLiteral("File")
                                                                     : suffix.toUpper() + QStringLiteral(" file"))
                                                 : mime.comment();
        it = m_typeCache.insert(suffix, { comment, icon });
    }
    return it->first;
}

QString EntryModel::iconFor(int node) const
{
    const EntryNode &n = m_tree->node(node);
    if (n.isDir)
        return QStringLiteral("folder");
    const qa::ArchiveEntry *e = m_tree->entry(node);
    if (e && e->isSymlink)
        return QStringLiteral("link");
    typeText(node);
    return m_typeCache.value(QFileInfo(n.name).completeSuffix().toLower()).second;
}

QVariant EntryModel::data(const QModelIndex &index, int role) const
{
    if (!m_tree || !index.isValid() || index.row() >= m_rows.size())
        return {};
    const int node = m_rows.at(index.row());
    const EntryNode &n = m_tree->node(node);
    const qa::ArchiveEntry *e = m_tree->entry(node);
    switch (role) {
    case NameRole: return n.name;
    case PathRole: return n.path;
    case IsDirRole: return n.isDir;
    case SizeRole: return double(n.size);
    case SizeTextRole:
        if (n.isDir)
            return n.files == 1 ? QStringLiteral("1 file") : QStringLiteral("%1 files").arg(n.files);
        return fmt::size(e ? e->size : -1);
    case PackedTextRole: return n.isDir ? fmt::size(n.packed) : fmt::size(e ? e->packedSize : -1);
    case RatioTextRole: return fmt::ratio(n.packed, n.size);
    case ModifiedTextRole: return e ? fmt::dateTime(e->modified) : QString();
    case TypeTextRole: return typeText(node);
    case IconRole: return iconFor(node);
    case EncryptedRole: return e && e->encrypted;
    case IsLinkRole: return e && (e->isSymlink || e->isHardlink);
    case LinkTargetRole: return e ? e->linkTarget : QString();
    case MethodRole: return e ? e->method : QString();
    case CrcRole: return e ? e->crc : QString();
    case ModeTextRole: return e ? (e->mode ? fmt::permissions(e->mode) : e->attributes) : QString();
    case SelectedRole: return m_selected.contains(n.path);
    case LocationRole: return qa::parentEntryPath(n.path);
    }
    return {};
}

void EntryModel::setSortKey(const QString &key)
{
    if (m_sortKey == key)
        return;
    m_sortKey = key;
    beginResetModel();
    resort();
    endResetModel();
    emit sortChanged();
}

void EntryModel::setSortAscending(bool ascending)
{
    if (m_ascending == ascending)
        return;
    m_ascending = ascending;
    beginResetModel();
    resort();
    endResetModel();
    emit sortChanged();
}

void EntryModel::sortBy(const QString &key)
{
    if (key == m_sortKey) {
        setSortAscending(!m_ascending);
        return;
    }
    m_ascending = key == QLatin1String("name") || key == QLatin1String("type");
    setSortKey(key);
}

void EntryModel::resort()
{
    if (!m_tree)
        return;
    const QString current = m_current >= 0 && m_current < m_rows.size() ? m_tree->node(m_rows.at(m_current)).path
                                                                         : QString();
    auto key = [&](int node) -> std::pair<qint64, QString> {
        const EntryNode &n = m_tree->node(node);
        const qa::ArchiveEntry *e = m_tree->entry(node);
        if (m_sortKey == QLatin1String("size")) return { n.size, {} };
        if (m_sortKey == QLatin1String("packed")) return { n.packed, {} };
        if (m_sortKey == QLatin1String("modified")) return { e && e->modified.isValid() ? e->modified.toSecsSinceEpoch() : 0, {} };
        if (m_sortKey == QLatin1String("ratio")) return { n.size > 0 && n.packed >= 0 ? (n.packed * 1000) / n.size : -1, {} };
        if (m_sortKey == QLatin1String("type")) return { 0, typeText(node) };
        return { 0, {} };
    };
    std::stable_sort(m_rows.begin(), m_rows.end(), [&](int a, int b) {
        const EntryNode &na = m_tree->node(a), &nb = m_tree->node(b);
        if (na.isDir != nb.isDir)
            return na.isDir;   // folders first in both directions
        const auto ka = key(a), kb = key(b);
        int c = 0;
        if (ka.first != kb.first) c = ka.first < kb.first ? -1 : 1;
        else if (ka.second != kb.second) c = m_collator.compare(ka.second, kb.second);
        if (c == 0) c = m_collator.compare(na.name, nb.name);
        if (c == 0) c = m_collator.compare(na.path, nb.path);
        return m_ascending ? c < 0 : c > 0;
    });
    m_current = current.isEmpty() ? -1 : rowOfPath(current);
}

void EntryModel::setCurrentRow(int row)
{
    if (row < -1 || row >= m_rows.size() || row == m_current)
        return;
    m_current = row;
    emit currentRowChanged();
}

void EntryModel::notifySelection()
{
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1), { SelectedRole });
    emit selectionChanged();
}

void EntryModel::selectRow(int row, int modifiers)
{
    if (row < 0 || row >= m_rows.size())
        return;
    const QString path = m_tree->node(m_rows.at(row)).path;
    if (modifiers & Qt::ShiftModifier) {
        const int anchor = m_anchor >= 0 ? m_anchor : row;
        if (!(modifiers & Qt::ControlModifier))
            m_selected.clear();
        for (int r = qMin(anchor, row); r <= qMax(anchor, row); ++r)
            m_selected.insert(m_tree->node(m_rows.at(r)).path);
    } else if (modifiers & Qt::ControlModifier) {
        if (m_selected.contains(path))
            m_selected.remove(path);
        else
            m_selected.insert(path);
        m_anchor = row;
    } else {
        m_selected = { path };
        m_anchor = row;
    }
    setCurrentRow(row);
    notifySelection();
}

void EntryModel::ensureSelected(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    if (!m_selected.contains(m_tree->node(m_rows.at(row)).path))
        selectRow(row, 0);
}

void EntryModel::moveCurrent(int delta, bool extend)
{
    if (m_rows.isEmpty())
        return;
    const int row = std::clamp(m_current < 0 ? (delta > 0 ? 0 : int(m_rows.size()) - 1) : m_current + delta,
                               0, int(m_rows.size()) - 1);
    selectRow(row, extend ? Qt::ShiftModifier : 0);
}

void EntryModel::selectAll()
{
    for (int node : m_rows)
        m_selected.insert(m_tree->node(node).path);
    notifySelection();
}

void EntryModel::clearSelection()
{
    m_selected.clear();
    notifySelection();
}

void EntryModel::invertSelection()
{
    QSet<QString> next;
    for (int node : m_rows) {
        const QString &p = m_tree->node(node).path;
        if (!m_selected.contains(p))
            next.insert(p);
    }
    m_selected = next;
    notifySelection();
}

void EntryModel::selectPaths(const QStringList &paths)
{
    m_selected = QSet<QString>(paths.cbegin(), paths.cend());
    if (!paths.isEmpty())
        setCurrentRow(rowOfPath(paths.first()));
    notifySelection();
}

QStringList EntryModel::selectedPaths() const
{
    QStringList out;
    for (int node : m_rows)   // keep display order
        if (m_selected.contains(m_tree->node(node).path))
            out << m_tree->node(node).path;
    return out;
}

QString EntryModel::selectionSummary() const
{
    if (m_selected.isEmpty() || !m_tree)
        return {};
    qint64 bytes = 0;
    for (const QString &p : m_selected)
        if (const int n = m_tree->find(p); n >= 0)
            bytes += m_tree->node(n).size;
    return QStringLiteral("%1 selected · %2").arg(m_selected.size()).arg(fmt::size(bytes));
}

QString EntryModel::pathAt(int row) const
{
    return row >= 0 && row < m_rows.size() && m_tree ? m_tree->node(m_rows.at(row)).path : QString();
}

bool EntryModel::isDirAt(int row) const
{
    return row >= 0 && row < m_rows.size() && m_tree && m_tree->node(m_rows.at(row)).isDir;
}

int EntryModel::rowOfPath(const QString &path) const
{
    for (int r = 0; r < m_rows.size(); ++r)
        if (m_tree->node(m_rows.at(r)).path == path)
            return r;
    return -1;
}
