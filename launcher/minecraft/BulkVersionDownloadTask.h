#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

#include "QObjectPtr.h"
#include "tasks/Task.h"

class INISettingsObject;
class MinecraftInstance;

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
    void finishCurrent();
    void complete();

    QList<Download> m_downloads;
    int m_index = 0;
    QStringList m_failures;
    QString m_instanceRoot;
    std::shared_ptr<INISettingsObject> m_instanceSettings;
    std::shared_ptr<MinecraftInstance> m_instance;
    Task::Ptr m_currentTask;
    bool m_abortRequested = false;
};
