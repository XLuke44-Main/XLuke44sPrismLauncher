#include "LibrariesTask.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "Application.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

LibrariesTask::LibrariesTask(MinecraftInstance* inst)
    : m_profile(inst->getPackProfile().get()),
      m_instance(inst),
      m_displayName(inst->name()),
      m_localLibraryPath(inst->getLocalLibraryPath()),
      m_jarModsPath(inst->jarModsDir()),
      m_useInstanceSettings(true)
{}

LibrariesTask::LibrariesTask(PackProfile* profile, QString displayName, QString localLibraryPath, QString jarModsPath, bool disableValidation)
    : m_profile(profile),
      m_displayName(std::move(displayName)),
      m_localLibraryPath(std::move(localLibraryPath)),
      m_jarModsPath(std::move(jarModsPath)),
      m_disableValidation(disableValidation)
{}

void LibrariesTask::executeTask()
{
    if (!m_profile) {
        emitFailed(tr("The version profile is no longer available."));
        return;
    }

    setStatus(tr("Downloading required library files..."));
    qDebug() << m_displayName << ": downloading libraries";
    auto profile = m_profile->getProfile();
    auto downloadJob = makeShared<NetJob>(tr("Libraries for %1").arg(m_displayName), APPLICATION->network());
    this->downloadJob = downloadJob;
    auto metacache = APPLICATION->metacache();
    const bool disableValidation = m_useInstanceSettings
                                       ? m_instance->settings()->get("DisableValidation").toBool()
                                       : m_disableValidation;

    
    
    
    
    QSet<QString> scheduledFiles;
    auto processArtifactPool = [&](const QList<LibraryPtr>& pool, QStringList& errors, const QString& localPath) {
        for (const auto& lib : pool) {
            if (!lib) {
                emitFailed(tr("Null jar is specified in the metadata, aborting."));
                return false;
            }

            QStringList jar, native, native32, native64;
            lib->getApplicableFiles(m_profile->runtimeContext(), jar, native, native32, native64, localPath);
            const QStringList destinations = jar + native + native32 + native64;
            auto destinationKey = [](const QString& path) {
                QString key = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
                key = key.toCaseFolded();
#endif
                return key;
            };
            bool alreadyScheduled = !destinations.isEmpty();
            for (const auto& destination : destinations) {
                if (!scheduledFiles.contains(destinationKey(destination))) {
                    alreadyScheduled = false;
                    break;
                }
            }
            if (alreadyScheduled)
                continue;
            for (const auto& destination : destinations)
                scheduledFiles.insert(destinationKey(destination));

            auto actions = lib->getDownloads(m_profile->runtimeContext(), metacache.get(), errors, localPath, disableValidation);
            for (const auto& action : actions)
                downloadJob->addNetAction(action);
        }
        return true;
    };

    QStringList failedLocalLibraries;
    QList<LibraryPtr> libArtifactPool;
    libArtifactPool.append(profile->getLibraries());
    libArtifactPool.append(profile->getNativeLibraries());
    libArtifactPool.append(profile->getMavenFiles());
    for (const auto& agent : profile->getAgents())
        libArtifactPool.append(agent->library());
    libArtifactPool.append(profile->getMainJar());
    if (!processArtifactPool(libArtifactPool, failedLocalLibraries, m_localLibraryPath)) {
        this->downloadJob.reset();
        return;
    }

    QStringList failedLocalJarMods;
    if (!processArtifactPool(profile->getJarMods(), failedLocalJarMods, m_jarModsPath)) {
        this->downloadJob.reset();
        return;
    }
    if (!failedLocalJarMods.isEmpty() || !failedLocalLibraries.isEmpty()) {
        this->downloadJob.reset();
        emitFailed(tr("Some artifacts marked as 'local' are missing their files:\n%1\n\nAdd the files or remove the packages that require them.")
                       .arg((failedLocalLibraries + failedLocalJarMods).join("\n")));
        return;
    }

    connect(this->downloadJob.get(), &NetJob::succeeded, this, &LibrariesTask::emitSucceeded);
    connect(this->downloadJob.get(), &NetJob::failed, this, &LibrariesTask::jarlibFailed);
    connect(this->downloadJob.get(), &NetJob::aborted, this, [this] { emitFailed(tr("Aborted")); });
    connect(this->downloadJob.get(), &NetJob::progress, this, &LibrariesTask::progress);
    connect(this->downloadJob.get(), &NetJob::stepProgress, this, &LibrariesTask::propagateStepProgress);
    this->downloadJob->start();
}

bool LibrariesTask::canAbort() const { return true; }

void LibrariesTask::jarlibFailed(QString reason)
{
    emitFailed(tr("Game update failed: it was impossible to fetch the required libraries.\nReason:\n%1").arg(reason));
}

bool LibrariesTask::abort()
{
    if (downloadJob)
        return downloadJob->abort();
    qWarning() << "Prematurely aborted LibrariesTask";
    return true;
}
