#pragma once
#include "minecraft/VersionFilterData.h"
#include "net/NetJob.h"
#include "tasks/Task.h"
#include <QString>

class MinecraftInstance;
class PackProfile;

class FMLLibrariesTask : public Task {
    Q_OBJECT
   public:
    explicit FMLLibrariesTask(MinecraftInstance* inst);


    FMLLibrariesTask(PackProfile* profile, QString displayName, bool cacheOnly);
    virtual ~FMLLibrariesTask() = default;

    void executeTask() override;
    bool canAbort() const override;

   private slots:
    void fmllibsFinished();
    void fmllibsFailed(QString reason);

   public slots:
    bool abort() override;

   private:
    PackProfile* m_profile = nullptr;
    MinecraftInstance* m_instance = nullptr;
    QString m_displayName;
    bool m_cacheOnly = false;
    NetJob::Ptr downloadJob;
    QList<FMLlib> fmlLibsToProcess;
};
