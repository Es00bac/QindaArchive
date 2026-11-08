// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// The rows of the file list: the children of the current folder, or search
// results across the whole archive. Owns sorting and multi-selection, keyed
// by entry path so selection survives re-sorting.
#include "entry_tree.h"
#include <QAbstractListModel>
#include <QCollator>
#include <QSet>

class EntryModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending WRITE setSortAscending NOTIFY sortChanged)
    Q_PROPERTY(int currentRow READ currentRow WRITE setCurrentRow NOTIFY currentRowChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    Q_PROPERTY(QString selectionSummary READ selectionSummary NOTIFY selectionChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY countChanged)
public:
    enum Role {
        NameRole = Qt::UserRole + 1, PathRole, IsDirRole, SizeRole, SizeTextRole, PackedTextRole,
        RatioTextRole, ModifiedTextRole, TypeTextRole, IconRole, EncryptedRole, IsLinkRole,
        LinkTargetRole, MethodRole, CrcRole, ModeTextRole, SelectedRole, LocationRole,
    };
    explicit EntryModel(QObject *parent = nullptr);

    void setTree(const EntryTree *tree);         // resets
    void showFolder(int node);
    void showSearch(const QList<int> &nodes);
    int nodeAt(int row) const { return row >= 0 && row < m_rows.size() ? m_rows.at(row) : -1; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_rows.size()); }
    QString sortKey() const { return m_sortKey; }
    void setSortKey(const QString &key);
    bool sortAscending() const { return m_ascending; }
    void setSortAscending(bool ascending);
    int currentRow() const { return m_current; }
    void setCurrentRow(int row);
    bool searching() const { return m_searching; }

    int selectionCount() const { return int(m_selected.size()); }
    QString selectionSummary() const;
    QStringList selectedPaths() const;

    Q_INVOKABLE void sortBy(const QString &key);  // same key toggles order
    // modifiers: Qt.ControlModifier toggles, Qt.ShiftModifier extends from the anchor
    Q_INVOKABLE void selectRow(int row, int modifiers);
    Q_INVOKABLE void ensureSelected(int row);     // right-click: keep a selection that contains row
    Q_INVOKABLE void moveCurrent(int delta, bool extend);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void invertSelection();
    Q_INVOKABLE void selectPaths(const QStringList &paths);
    Q_INVOKABLE QString pathAt(int row) const;
    Q_INVOKABLE bool isDirAt(int row) const;
    Q_INVOKABLE int rowOfPath(const QString &path) const;

signals:
    void countChanged();
    void sortChanged();
    void currentRowChanged();
    void selectionChanged();

private:
    void resort();
    void notifySelection();
    QString typeText(int node) const;
    QString iconFor(int node) const;
    const EntryTree *m_tree = nullptr;
    QList<int> m_rows;
    QSet<QString> m_selected;
    QString m_sortKey = QStringLiteral("name");
    bool m_ascending = true;
    bool m_searching = false;
    int m_current = -1;
    int m_anchor = -1;
    QCollator m_collator;
    mutable QHash<QString, QPair<QString, QString>> m_typeCache;  // suffix -> (comment, icon)
};
