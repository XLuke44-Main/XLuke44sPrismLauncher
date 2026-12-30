#pragma once
#include "net/NetJob.h"
#include "tasks/Task.h"
#include <QString>

class MinecraftInstance;
class PackProfile;

class LibrariesTask : public Task {
    Q_OBJECT
   public:
    explicit LibrariesTask(MinecraftInstance* inst);
    LibrariesTask(PackProfile* profile, QString displayName, QString localLibraryPath = QString(), QString jarModsPath = QString(), bool disableValidation = false);
    virtual ~LibrariesTask() = default;

    void executeTask() override;
    bool canAbort() const override;

   private slots:
    void jarlibFailed(QString reason);

   public slots:
    bool abort() override;

   private:
    PackProfile* m_profile = nullptr;
    MinecraftInstance* m_instance = nullptr;
    QString m_displayName;
    QString m_localLibraryPath;
    QString m_jarModsPath;
    bool m_disableValidation = false;
    bool m_useInstanceSettings = false;
    NetJob::Ptr downloadJob;
};
