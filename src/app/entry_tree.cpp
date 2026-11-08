// SPDX-License-Identifier: LGPL-3.0-or-later
#include "entry_tree.h"
#include "path_safety.h"

using namespace qa;

void EntryTree::clear()
{
    m_entries.clear();
    m_nodes.clear();
    m_index.clear();
    m_files = m_folders = 0;
}

const ArchiveEntry *EntryTree::entry(int index) const
{
    const int e = m_nodes.at(index).entry;
    return e >= 0 && e < m_entries.size() ? &m_entries.at(e) : nullptr;
}

int EntryTree::ensureFolder(const QString &path)
{
    if (path.isEmpty())
        return 0;
    if (const int found = m_index.value(path, -1); found >= 0) {
        m_nodes[found].isDir = true;
        return found;
    }
    const int parent = ensureFolder(parentEntryPath(path));
    EntryNode n;
    n.path = path;
    n.name = entryFileName(path);
    n.parent = parent;
    n.isDir = true;
    const int index = int(m_nodes.size());
    m_nodes << n;
    m_nodes[parent].children << index;
    m_index.insert(path, index);
    return index;
}

void EntryTree::build(const ArchiveListing &listing)
{
    clear();
    m_entries = listing.entries;
    EntryNode root;
    root.isDir = true;
    m_nodes << root;
    m_index.insert(QString(), 0);
    for (int i = 0; i < m_entries.size(); ++i) {
        const ArchiveEntry &e = m_entries.at(i);
        const QString path = normalizeEntryPath(e.path);
        if (path.isEmpty())
            continue;
        if (e.isDir) {
            const int n = ensureFolder(path);
            m_nodes[n].entry = i;
            continue;
        }
        int n = m_index.value(path, -1);
        if (n < 0) {
            const int parent = ensureFolder(parentEntryPath(path));
            EntryNode node;
            node.path = path;
            node.name = entryFileName(path);
            node.parent = parent;
            n = int(m_nodes.size());
            m_nodes << node;
            m_nodes[parent].children << n;
            m_index.insert(path, n);
        }
        m_nodes[n].entry = i;   // a later duplicate (tar appends) wins
    }
    // Sizes bottom-up: children always have larger indices than parents.
    for (int i = int(m_nodes.size()) - 1; i >= 0; --i) {
        EntryNode &n = m_nodes[i];
        if (!n.isDir) {
            const ArchiveEntry &e = m_entries.at(n.entry);
            n.size = qMax<qint64>(0, e.size);
            n.packed = e.packedSize;
            n.files = 1;
            ++m_files;
        } else if (i > 0) {
            ++m_folders;
        }
        if (n.parent >= 0) {
            EntryNode &p = m_nodes[n.parent];
            p.size += n.size;
            p.files += n.files;
            if (n.packed >= 0 && p.packed >= 0)
                p.packed += n.packed;
            else
                p.packed = -1;
        }
    }
}

QList<int> EntryTree::search(const QString &text, int limit) const
{
    QList<int> out;
    const QString needle = text.trimmed();
    if (needle.isEmpty())
        return out;
    for (int i = 1; i < m_nodes.size() && out.size() < limit; ++i)
        if (m_nodes.at(i).name.contains(needle, Qt::CaseInsensitive))
            out << i;
    return out;
}
