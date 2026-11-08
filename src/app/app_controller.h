// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Application state for QML ("App"): open archive tabs, the job list and
// prompt routing, create/extract entry points, backend and format catalogues,
// settings and recent files, and the command-line batch modes.
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QStringList>
#include <QVariantList>

class ArchiveDocument;
class Job;

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList documents READ documents NOTIFY documentsChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentChanged)
    Q_PROPERTY(QObject *current READ current NOTIFY currentChanged)
    Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
    Q_PROPERTY(int activeJobs READ activeJobs NOTIFY jobsChanged)
    Q_PROPERTY(QObject *promptJob READ promptJob NOTIFY promptJobChanged)
    Q_PROPERTY(QVariantList createFormats READ createFormats NOTIFY backendsChanged)
    Q_PROPERTY(QVariantList supportMatrix READ supportMatrix NOTIFY backendsChanged)
    Q_PROPERTY(QVariantList backends READ backends NOTIFY backendsChanged)
    Q_PROPERTY(QStringList recentArchives READ recentArchives NOTIFY recentChanged)
    Q_PROPERTY(QStringList openMimeTypes READ openMimeTypes CONSTANT)
    Q_PROPERTY(QString homeDir READ homeDir CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString batchMode READ batchMode CONSTANT)
    Q_PROPERTY(QStringList batchPaths READ batchPaths CONSTANT)
    Q_PROPERTY(QString overwritePolicy READ overwritePolicy WRITE setOverwritePolicy NOTIFY settingsChanged)
    Q_PROPERTY(bool openAfterExtract READ openAfterExtract WRITE setOpenAfterExtract NOTIFY settingsChanged)
    Q_PROPERTY(QString lastFormat READ lastFormat WRITE setLastFormat NOTIFY settingsChanged)
    Q_PROPERTY(QString lastExtractDir READ lastExtractDir WRITE setLastExtractDir NOTIFY settingsChanged)
public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    QVariantList documents() const;
    int currentIndex() const { return m_current; }
    void setCurrentIndex(int index);
    QObject *current() const;
    QVariantList jobs() const;
    int activeJobs() const;
    QObject *promptJob() const;
    QVariantList createFormats() const;
    QVariantList supportMatrix() const;
    QVariantList backends() const;
    QStringList recentArchives() const;
    QStringList openMimeTypes() const;
    QString homeDir() const;
    QString version() const;
    QString batchMode() const { return m_batchMode; }
    QStringList batchPaths() const { return m_batchPaths; }
    QString overwritePolicy() const;
    void setOverwritePolicy(const QString &value);
    bool openAfterExtract() const;
    void setOpenAfterExtract(bool value);
    QString lastFormat() const;
    void setLastFormat(const QString &value);
    QString lastExtractDir() const;
    void setLastExtractDir(const QString &value);

    // Batch modes from the command line: "extract-here", "extract-to", "extract",
    // "compress", "compress-as", "add-to". Set before QML loads.
    void setBatch(const QString &mode, const QStringList &paths, const QString &argument);
    Q_INVOKABLE void startBatch();

    Q_INVOKABLE void open(const QString &pathOrUrl);
    Q_INVOKABLE void openUrls(const QVariantList &urls);
    Q_INVOKABLE void closeDocument(int index);
    Q_INVOKABLE void reloadCurrent();
    Q_INVOKABLE QString toLocalPath(const QVariant &url) const;
    Q_INVOKABLE QStringList toLocalPaths(const QVariantList &urls) const;
    Q_INVOKABLE bool isArchive(const QString &path) const;
    Q_INVOKABLE QVariantMap formatInfo(const QString &formatId) const;
    Q_INVOKABLE QString formatForFileName(const QString &fileName) const;
    // {folder, name, path} for a new archive of `formatId` made from `paths`.
    Q_INVOKABLE QVariantMap suggestCreate(const QStringList &paths, const QString &formatId) const;
    Q_INVOKABLE QString withSuffix(const QString &name, const QString &formatId) const;
    Q_INVOKABLE bool exists(const QString &path) const;
    // opts: paths, output, format, level, method, solid, password, encryptHeaders,
    // encryptionMethod, volumeSizeMB, comment, replace, openAfter
    Q_INVOKABLE Job *createArchive(const QVariantMap &opts);
    // Extract archive files without opening them (file manager style).
    // destination "" = smart "Extract here" next to each archive.
    Q_INVOKABLE void extractFiles(const QStringList &archives, const QString &destination);
    Q_INVOKABLE void openPath(const QString &path) const;
    Q_INVOKABLE void revealPath(const QString &path) const;
    Q_INVOKABLE void clearFinishedJobs();
    Q_INVOKABLE void dismissJob(QObject *job);
    Q_INVOKABLE void refreshBackends();
    Q_INVOKABLE void clearRecent();
    Q_INVOKABLE QString humanSize(double bytes) const;
    Q_INVOKABLE QString parentDir(const QString &path) const;
    Q_INVOKABLE QString fileName(const QString &path) const;

signals:
    void documentsChanged();
    void currentChanged();
    void jobsChanged();
    void promptJobChanged();
    void backendsChanged();
    void recentChanged();
    void settingsChanged();
    void createRequested(const QStringList &paths);
    void extractRequested(const QStringList &archives);
    void notify(const QString &title, const QString &text, const QString &variant);
    void batchFinished(int exitCode);

private:
    void adoptJob(Job *job);
    void pruneCache();
    void addRecent(const QString &path);
    void checkBatchDone();
    QList<QPointer<ArchiveDocument>> m_documents;
    QList<QPointer<Job>> m_jobs;
    int m_current = -1;
    mutable QSettings m_settings;
    QString m_batchMode;
    QStringList m_batchPaths;
    QString m_batchArgument;
    bool m_batchFailed = false;
};
