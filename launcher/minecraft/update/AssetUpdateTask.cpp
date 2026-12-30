#include "AssetUpdateTask.h"

#include "minecraft/AssetsUtils.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "net/ChecksumValidator.h"
#include "Application.h"
#include "net/ApiDownload.h"

AssetUpdateTask::AssetUpdateTask(MinecraftInstance* inst)
    : m_profile(inst->getPackProfile().get()), m_instance(inst), m_displayName(inst->name()), m_useInstanceSettings(true)
{}

AssetUpdateTask::AssetUpdateTask(PackProfile* profile, QString displayName, bool disableValidation)
    : m_profile(profile), m_displayName(std::move(displayName)), m_disableValidation(disableValidation)
{}

AssetUpdateTask::~AssetUpdateTask() = default;

void AssetUpdateTask::executeTask()
{
    if (!m_profile) {
        emitFailed(tr("The version profile is no longer available."));
        return;
    }
    if (!m_profile->shouldDownloadResources()) {
        qDebug() << m_displayName << ": skipping Minecraft resource update";
        emitSucceeded();
        return;
    }

    setStatus(tr("Updating assets index..."));
    auto profile = m_profile->getProfile();
    auto assets = profile->getMinecraftAssets();
    if (!assets) {
        
        
        qDebug() << m_displayName << ": skipping asset update because this version has no asset index";
        emitSucceeded();
        return;
    }
    const QString indexName = assets->id + ".json";
    auto job = makeShared<NetJob>(tr("Asset index for %1").arg(m_displayName), APPLICATION->network());
    auto metacache = APPLICATION->metacache();
    auto entry = metacache->resolveEntry("asset_indexes", indexName);


    const bool disableValidation = m_useInstanceSettings
                                       ? m_instance->settings()->get("DisableValidation").toBool()
                                       : m_disableValidation;
    auto dl = Net::ApiDownload::makeCached(assets->url, entry);
    if (!disableValidation && !assets->sha1.isEmpty()) {
        auto rawSha1 = QByteArray::fromHex(assets->sha1.toLatin1());
        dl->addValidator(new Net::ChecksumValidator(QCryptographicHash::Sha1, rawSha1));
    }
    job->addNetAction(dl);
    downloadJob = job;

    connect(downloadJob.get(), &NetJob::succeeded, this, &AssetUpdateTask::assetIndexFinished);
    connect(downloadJob.get(), &NetJob::failed, this, &AssetUpdateTask::assetIndexFailed);
    connect(downloadJob.get(), &NetJob::aborted, this, [this] { emitFailed(tr("Aborted")); });
    connect(downloadJob.get(), &NetJob::progress, this, &AssetUpdateTask::progress);
    connect(downloadJob.get(), &NetJob::stepProgress, this, &AssetUpdateTask::propagateStepProgress);
    qDebug() << m_displayName << ": Starting asset index download";
    downloadJob->start();
}

bool AssetUpdateTask::canAbort() const { return true; }

void AssetUpdateTask::assetIndexFinished()
{
    AssetsIndex index;
    auto profile = m_profile->getProfile();
    auto assets = profile->getMinecraftAssets();
    const QString indexPath = "assets/indexes/" + assets->id + ".json";
    QString error;
    if (!AssetsUtils::loadAssetsIndexJson(assets->id, indexPath, index, &error)) {
        auto entry = APPLICATION->metacache()->resolveEntry("asset_indexes", assets->id + ".json");
        APPLICATION->metacache()->evictEntry(entry);
        emitFailed(tr("Failed to read the assets index: %1").arg(error));
        return;
    }

    const bool disableValidation = m_useInstanceSettings
                                       ? m_instance->settings()->get("DisableValidation").toBool()
                                       : m_disableValidation;
    auto job = index.getDownloadJob(disableValidation);
    if (job) {
        setStatus(tr("Getting the assets files from Mojang..."));
        downloadJob = job;
        connect(downloadJob.get(), &NetJob::succeeded, this, [this] { emitSucceeded(); });
        connect(downloadJob.get(), &NetJob::failed, this, &AssetUpdateTask::assetsFailed);
        connect(downloadJob.get(), &NetJob::aborted, this, [this] { emitFailed(tr("Aborted")); });
        connect(downloadJob.get(), &NetJob::progress, this, &AssetUpdateTask::progress);
        connect(downloadJob.get(), &NetJob::stepProgress, this, &AssetUpdateTask::propagateStepProgress);
        downloadJob->start();
        return;
    }
    emitSucceeded();
}

void AssetUpdateTask::assetIndexFailed(QString reason)
{
    emitFailed(tr("Failed to download the assets index:\n%1").arg(reason));
}

void AssetUpdateTask::assetsFailed(QString reason)
{
    emitFailed(tr("Failed to download assets:\n%1").arg(reason));
}

bool AssetUpdateTask::abort()
{
    if (downloadJob)
        return downloadJob->abort();
    qWarning() << "Prematurely aborted AssetUpdateTask";
    return true;
}
