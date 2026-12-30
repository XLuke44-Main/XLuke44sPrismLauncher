#pragma once
#include "net/NetJob.h"
#include "tasks/Task.h"
#include <QString>

class MinecraftInstance;
class PackProfile;

class AssetUpdateTask : public Task {
    Q_OBJECT
   public:
    explicit AssetUpdateTask(MinecraftInstance* inst);
    AssetUpdateTask(PackProfile* profile, QString displayName, bool disableValidation = false);
    virtual ~AssetUpdateTask();

    void executeTask() override;
    bool canAbort() const override;

   private slots:
    void assetIndexFinished();
    void assetIndexFailed(QString reason);
    void assetsFailed(QString reason);

   public slots:
    bool abort() override;

   private:
    PackProfile* m_profile = nullptr;
    MinecraftInstance* m_instance = nullptr;
    QString m_displayName;
    bool m_disableValidation = false;
    bool m_useInstanceSettings = false;
    NetJob::Ptr downloadJob;
};
