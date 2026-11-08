// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Folder hierarchy over a flat ArchiveListing. Archives often omit folder
// entries ("a/b/c.txt" without "a/" and "a/b/"); those parents are
// synthesized so every path is navigable. Node 0 is the root.
#include "archive_types.h"
#include <QHash>
#include <QList>
#include <QString>

struct EntryNode {
    QString path;          // normalized; "" for the root
    QString name;
    int parent = -1;
    int entry = -1;        // index into listing.entries, -1 for synthesized folders
    bool isDir = false;
    QList<int> children;
    qint64 size = 0;       // recursive for folders
    qint64 packed = 0;     // recursive for folders; -1 when unknown
    int files = 0;         // recursive file count for folders
};

class EntryTree {
public:
    void build(const qa::ArchiveListing &listing);
    void clear();

    int root() const { return 0; }
    int find(const QString &path) const { return m_index.value(path, -1); }
    const EntryNode &node(int index) const { return m_nodes.at(index); }
    int nodeCount() const { return int(m_nodes.size()); }
    const qa::ArchiveEntry *entry(int index) const;

    // Case-insensitive substring search over names; at most `limit` nodes.
    QList<int> search(const QString &text, int limit = 5000) const;

    int fileCount() const { return m_files; }
    int folderCount() const { return m_folders; }
    qint64 totalSize() const { return m_nodes.isEmpty() ? 0 : m_nodes.first().size; }
    qint64 totalPacked() const { return m_nodes.isEmpty() ? -1 : m_nodes.first().packed; }

private:
    int ensureFolder(const QString &path);
    QList<qa::ArchiveEntry> m_entries;
    QList<EntryNode> m_nodes;
    QHash<QString, int> m_index;
    int m_files = 0;
    int m_folders = 0;
};
