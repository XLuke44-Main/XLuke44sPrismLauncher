#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

#include "tasks/Task.h"

class PackProfile;

class BulkVersionDownloadTask : public Task {
    Q_OBJECT
   public:
    struct Download {
        QString minecraftVersion;
        QString loaderUid;
        QString loaderName;
        QString loaderVersion;
    };

    explicit BulkVersionDownloadTask(QList<Download> downloads, QObject* parent = nullptr);
    bool canAbort() const override;

   protected:
    void executeTask() override;

   public slots:
    bool abort() override;

   private:
    void startNext();
    void startArtifactTasks();
    void startCurrentTask();
    void taskSucceeded();
    void taskFailed(const QString& reason);
    void finishCurrent();
    void complete();
    QString currentLabel() const;

    QList<Download> m_downloads;
    int m_index = 0;
    int m_subtaskIndex = -1;
    QStringList m_failures;
    std::unique_ptr<PackProfile> m_profile;
    QList<Task::Ptr> m_subtasks;
    Task::Ptr m_currentTask;
    bool m_abortRequested = false;
    bool m_abortRequestedBeforeStart = false;
};
