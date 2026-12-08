#include "BulkVersionDownloadTask.h"

#include <QDir>
#include <QCryptographicHash>
#include <exception>
#include <utility>

#include "Application.h"
#include "Exception.h"
#include "net/Mode.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "settings/INISettingsObject.h"

BulkVersionDownloadTask::BulkVersionDownloadTask(QList<Download> downloads, QObject* parent)
    : Task(parent), m_downloads(std::move(downloads))
{}

bool BulkVersionDownloadTask::canAbort() const
{
    return true;
}

void BulkVersionDownloadTask::executeTask()
{
    m_index = 0;
    m_failures.clear();
    m_abortRequested = false;
    setProgress(0, qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
    startNext();
}

bool BulkVersionDownloadTask::abort()
{
    if (m_abortRequested)
        return true;
    m_abortRequested = true;
    if (m_currentTask && m_currentTask->canAbort())
        return m_currentTask->abort();
    finishCurrent();
    emitAborted();
    return true;
}

void BulkVersionDownloadTask::startNext()
{
    finishCurrent();
    if (m_abortRequested) {
        emitAborted();
        return;
    }
    if (m_index >= m_downloads.size()) {
        complete();
        return;
    }

    const auto download = m_downloads.at(m_index);
    const QString cacheBase = QDir(APPLICATION->settings()->get("InstanceDir").toString()).absoluteFilePath(".bulk-version-cache");
    const QByteArray cacheKey = QCryptographicHash::hash(
        (download.minecraftVersion + QLatin1Char('\n') + download.loaderUid + QLatin1Char('\n') + download.loaderVersion).toUtf8(),
        QCryptographicHash::Sha256).toHex();
    m_instanceRoot = QDir(cacheBase).filePath(QString::fromLatin1(cacheKey));
    if (!QDir().mkpath(m_instanceRoot)) {
        m_failures.append(tr("Minecraft %1: could not create a download cache directory").arg(download.minecraftVersion));
        ++m_index;
        startNext();
        return;
    }

    const QString root = m_instanceRoot;
    setStatus(tr("Downloading Minecraft %1%2 (%3 of %4)")
                  .arg(download.minecraftVersion,
                       download.loaderUid.isEmpty()
                           ? QString()
                           : tr(" with %1 %2").arg(download.loaderName.isEmpty() ? download.loaderUid : download.loaderName,
                                                    download.loaderVersion))
                  .arg(m_index + 1)
                  .arg(m_downloads.size()));
    setDetails(QString());

    try {
        m_instanceSettings = std::make_shared<INISettingsObject>(QDir(root).filePath("instance.cfg"));
        m_instance = std::make_shared<MinecraftInstance>(APPLICATION->settings(), m_instanceSettings, root);
        auto profile = m_instance->getPackProfile();
        profile->buildingFromScratch();
        profile->setComponentVersion("net.minecraft", download.minecraftVersion, true);
        if (!download.loaderUid.isEmpty())
            profile->setComponentVersion(download.loaderUid, download.loaderVersion);
        profile->saveNow();
        m_currentTask = m_instance->createUpdateTask(Net::Mode::Online);
    } catch (const Exception& error) {
        m_failures.append(tr("Minecraft %1: %2").arg(download.minecraftVersion, error.cause()));
        ++m_index;
        startNext();
        return;
    } catch (const std::exception& error) {
        m_failures.append(tr("Minecraft %1: %2").arg(download.minecraftVersion, QString::fromLocal8Bit(error.what())));
        ++m_index;
        startNext();
        return;
    }

    if (!m_currentTask) {
        m_failures.append(tr("Minecraft %1: could not create the download task").arg(download.minecraftVersion));
        ++m_index;
        startNext();
        return;
    }

    connect(m_currentTask.get(), &Task::progress, this, [this](qint64 current, qint64 total) {
        const qint64 localProgress = total > 0 ? qBound<qint64>(0, current * 100 / total, 100) : 0;
        setProgress(m_index * 100 + localProgress, qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
    });
    connect(m_currentTask.get(), &Task::status, this, &BulkVersionDownloadTask::setDetails);
    connect(m_currentTask.get(), &Task::details, this, &BulkVersionDownloadTask::setDetails);
    connect(m_currentTask.get(), &Task::succeeded, this, [this] {
        ++m_index;
        startNext();
    });
    connect(m_currentTask.get(), &Task::failed, this, [this](const QString& reason) {
        const auto download = m_downloads.at(m_index);
        const QString label = download.loaderUid.isEmpty()
                                  ? tr("Minecraft %1").arg(download.minecraftVersion)
                                  : tr("Minecraft %1, %2 %3").arg(download.minecraftVersion,
                                                                        download.loaderName.isEmpty() ? download.loaderUid : download.loaderName,
                                                                        download.loaderVersion);
        m_failures.append(tr("%1: %2").arg(label, reason));
        ++m_index;
        startNext();
    });
    connect(m_currentTask.get(), &Task::aborted, this, [this] {
        finishCurrent();
        emitAborted();
    });
    m_currentTask->start();
}

void BulkVersionDownloadTask::finishCurrent()
{
    if (m_currentTask) {
        disconnect(m_currentTask.get(), nullptr, this, nullptr);
        m_currentTask.reset();
    }
    m_instance.reset();
    m_instanceSettings.reset();
    m_instanceRoot.clear();
}

void BulkVersionDownloadTask::complete()
{
    finishCurrent();
    setProgress(m_downloads.size() * 100, qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
    if (m_failures.isEmpty()) {
        emitSucceeded();
        return;
    }
    const QString summary = tr("%1 of %2 version downloads failed:\n%3")
                                .arg(m_failures.size())
                                .arg(m_downloads.size())
                                .arg(m_failures.mid(0, 20).join("\n"));
    emitFailed(summary);
}
