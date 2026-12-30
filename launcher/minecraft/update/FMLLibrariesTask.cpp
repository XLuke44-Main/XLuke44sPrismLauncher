#include "FMLLibrariesTask.h"

#include <QFile>
#include <QFileInfo>
#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFilterData.h"
#include "Application.h"
#include "BuildConfig.h"
#include "net/ApiDownload.h"

FMLLibrariesTask::FMLLibrariesTask(MinecraftInstance* inst)
    : m_profile(inst->getPackProfile().get()), m_instance(inst), m_displayName(inst->name())
{}

FMLLibrariesTask::FMLLibrariesTask(PackProfile* profile, QString displayName, bool cacheOnly)
    : m_profile(profile), m_displayName(std::move(displayName)), m_cacheOnly(cacheOnly)
{}

void FMLLibrariesTask::executeTask()
{
    if (!m_profile) {
        emitFailed(tr("The version profile is no longer available."));
        return;
    }
    auto components = m_profile;
    auto profile = components->getProfile();
    if (!profile->hasTrait("legacyFML")) {
        emitSucceeded();
        return;
    }
    const QString minecraftVersion = components->getComponentVersion("net.minecraft");
    auto& mappings = g_VersionFilterData.fmlLibsMapping;
    if (!mappings.contains(minecraftVersion) || !components->getComponent("net.minecraftforge")) {
        emitSucceeded();
        return;
    }

    setStatus(tr("Checking for FML libraries..."));
    const auto& libs = mappings[minecraftVersion];
    for (const auto& lib : libs) {
        if (!m_cacheOnly && m_instance && QFileInfo(FS::PathCombine(m_instance->libDir(), lib.filename)).isFile())
            continue;
        fmlLibsToProcess.append(lib);
    }
    if (fmlLibsToProcess.isEmpty()) {
        emitSucceeded();
        return;
    }

    setStatus(tr("Downloading FML libraries..."));
    NetJob::Ptr job{ new NetJob(tr("FML libraries for %1").arg(m_displayName), APPLICATION->network()) };
    auto metacache = APPLICATION->metacache();
    Net::Download::Options options = Net::Download::Option::MakeEternal;
    for (const auto& lib : fmlLibsToProcess) {
        auto entry = metacache->resolveEntry("fmllibs", lib.filename);
        const QString url = BuildConfig.FMLLIBS_BASE_URL + lib.filename;
        job->addNetAction(Net::ApiDownload::makeCached(QUrl(url), entry, options));
    }

    connect(job.get(), &NetJob::succeeded, this, &FMLLibrariesTask::fmllibsFinished);
    connect(job.get(), &NetJob::failed, this, &FMLLibrariesTask::fmllibsFailed);
    connect(job.get(), &NetJob::aborted, this, [this] { emitFailed(tr("Aborted")); });
    connect(job.get(), &NetJob::progress, this, &FMLLibrariesTask::progress);
    connect(job.get(), &NetJob::stepProgress, this, &FMLLibrariesTask::propagateStepProgress);
    downloadJob = job;
    downloadJob->start();
}

bool FMLLibrariesTask::canAbort() const { return true; }

void FMLLibrariesTask::fmllibsFinished()
{
    downloadJob.reset();
    if (m_cacheOnly) {
        emitSucceeded();
        return;
    }
    if (!m_instance) {
        emitFailed(tr("The instance context is unavailable for FML library installation."));
        return;
    }
    setStatus(tr("Copying FML libraries into the instance..."));
    auto metacache = APPLICATION->metacache();
    int index = 0;
    for (const auto& lib : fmlLibsToProcess) {
        progress(index, fmlLibsToProcess.size());
        auto entry = metacache->resolveEntry("fmllibs", lib.filename);
        const QString target = FS::PathCombine(m_instance->libDir(), lib.filename);
        if (!FS::ensureFilePathExists(target)) {
            emitFailed(tr("Failed creating the FML library folder inside the instance."));
            return;
        }
        if (QFileInfo::exists(target) && !QFile::remove(target)) {
            emitFailed(tr("Failed replacing the existing Forge/FML library: %1.").arg(lib.filename));
            return;
        }
        if (!QFile::copy(entry->getFullPath(), target)) {
            emitFailed(tr("Failed copying Forge/FML library: %1.").arg(lib.filename));
            return;
        }
        ++index;
    }
    progress(index, fmlLibsToProcess.size());
    emitSucceeded();
}

void FMLLibrariesTask::fmllibsFailed(QString reason)
{
    const QStringList failed = downloadJob ? downloadJob->getFailedFiles() : QStringList();
    emitFailed(tr("Failed to download the following files:\n%1\n\nReason: %2\nPlease try again.").arg(failed.join("\n"), reason));
}

bool FMLLibrariesTask::abort()
{
    if (downloadJob)
        return downloadJob->abort();
    qWarning() << "Prematurely aborted FMLLibrariesTask";
    return true;
}
