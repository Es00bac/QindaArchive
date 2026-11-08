// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// One open archive (a tab): its listing, folder navigation, search and every
// operation on it. Operations run as Jobs; the document re-lists itself
// after a modification and keeps the user's place.
#include "archive_service.h"
#include "entry_model.h"
#include "entry_tree.h"
#include <QObject>
#include <QPointer>
#include <QVariantList>

class Job;

class ArchiveDocument : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(QString fileName READ fileName CONSTANT)
    Q_PROPERTY(QString archiveDir READ archiveDir CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY stateChanged)
    Q_PROPERTY(QString errorDetails READ errorDetails NOTIFY stateChanged)
    Q_PROPERTY(QString formatId READ formatId NOTIFY loaded)
    Q_PROPERTY(QString formatName READ formatName NOTIFY loaded)
    Q_PROPERTY(QString engineName READ engineName NOTIFY loaded)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY loaded)
    Q_PROPERTY(bool canAdd READ canAdd NOTIFY loaded)
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY loaded)
    Q_PROPERTY(bool canRename READ canRename NOTIFY loaded)
    Q_PROPERTY(bool canTest READ canTest NOTIFY loaded)
    Q_PROPERTY(bool encrypted READ encrypted NOTIFY loaded)
    Q_PROPERTY(bool singleFile READ singleFile NOTIFY loaded)
    Q_PROPERTY(QString summary READ summary NOTIFY loaded)
    Q_PROPERTY(QString comment READ comment NOTIFY loaded)
    Q_PROPERTY(QVariantList properties READ properties NOTIFY loaded)
    Q_PROPERTY(QString currentFolder READ currentFolder NOTIFY folderChanged)
    Q_PROPERTY(QVariantList breadcrumb READ breadcrumb NOTIFY folderChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY folderChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchChanged)
    Q_PROPERTY(EntryModel *entries READ entries CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString smartDestination READ smartDestination NOTIFY loaded)
    Q_PROPERTY(bool smartCreatesFolder READ smartCreatesFolder NOTIFY loaded)
public:
    explicit ArchiveDocument(const QString &path, QObject *parent = nullptr);

    QString path() const { return m_path; }
    QString fileName() const;
    QString archiveDir() const;
    QString state() const { return m_state; }
    QString errorText() const { return m_errorText; }
    QString errorDetails() const { return m_errorDetails; }
    QString formatId() const { return m_opened.listing.info.formatId; }
    QString formatName() const;
    QString engineName() const;
    bool readOnly() const { return m_opened.readOnly; }
    bool canAdd() const { return m_caps.testFlag(qa::Capability::Add); }
    bool canDelete() const { return m_caps.testFlag(qa::Capability::Delete); }
    bool canRename() const { return m_caps.testFlag(qa::Capability::Rename); }
    bool canTest() const { return m_caps.testFlag(qa::Capability::Test); }
    bool encrypted() const;
    bool singleFile() const;
    QString summary() const;
    QString comment() const { return m_opened.listing.info.comment; }
    QVariantList properties() const;
    QString currentFolder() const { return m_folder; }
    QVariantList breadcrumb() const;
    bool canGoUp() const { return !m_folder.isEmpty() || !m_search.isEmpty(); }
    QString searchText() const { return m_search; }
    void setSearchText(const QString &text);
    EntryModel *entries() { return &m_model; }
    bool busy() const { return m_busy > 0; }
    QString smartDestination() const;
    bool smartCreatesFolder() const;

    Q_INVOKABLE void reload();
    Q_INVOKABLE void cancelLoading();
    Q_INVOKABLE void enterFolder(const QString &path);
    Q_INVOKABLE void goUp();
    Q_INVOKABLE void activateRow(int row);
    Q_INVOKABLE QStringList selectedPaths() const { return m_model.selectedPaths(); }
    Q_INVOKABLE QVariantMap entryInfo(const QString &path) const;

    // options: paths (list; default = selection, empty = all), keepPaths (bool),
    // overwrite ("ask","overwrite","skip","rename","newer"), openAfter (bool)
    Q_INVOKABLE Job *extract(const QString &destination, const QVariantMap &options);
    Q_INVOKABLE Job *extractHere();
    Q_INVOKABLE Job *openEntry(const QString &path);
    Q_INVOKABLE Job *addPaths(const QStringList &localPaths, const QString &folder);
    Q_INVOKABLE Job *deletePaths(const QStringList &paths);
    Q_INVOKABLE Job *renameEntry(const QString &path, const QString &newName);
    Q_INVOKABLE Job *newFolder(const QString &name);
    Q_INVOKABLE Job *test();
    // Extracts `paths` into a fresh cache folder right now (GUI thread) and
    // returns their file:// URLs for an outgoing drag; empty on failure.
    Q_INVOKABLE QStringList dragUrls(const QStringList &paths);
    Q_INVOKABLE Job *convert(const QString &outputPath, const QString &formatId, const QVariantMap &options);

signals:
    void stateChanged();
    void loaded();
    void folderChanged();
    void searchChanged();
    void busyChanged();
    void jobStarted(Job *job);
    void message(const QString &title, const QString &text, const QString &variant);

private:
    Job *startJob(const QString &kind, const QString &title,
                  std::function<qa::Result(qa::OperationContext &, const qa::Interaction &, Job *)> work,
                  std::function<void(Job *, const qa::Result &)> done = {});
    Job *modify(const QString &title, qa::UpdateRequest request, const QStringList &selectAfter);
    void applyOpened(const qa::OpenResult &opened);
    void showCurrent();
    qa::ArchiveRef ref() const;

    QString m_path;
    QString m_state = QStringLiteral("loading");
    QString m_errorText;
    QString m_errorDetails;
    qa::OpenResult m_opened;
    qa::Capabilities m_caps;
    QString m_password;
    EntryTree m_tree;
    EntryModel m_model;
    QString m_folder;
    QString m_search;
    int m_busy = 0;
    QStringList m_selectAfterReload;
    QPointer<Job> m_openJob;
};
