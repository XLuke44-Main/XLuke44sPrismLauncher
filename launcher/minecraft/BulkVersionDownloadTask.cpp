#include "BulkVersionDownloadTask.h"

#include <QSysInfo>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QDebug>
#include <exception>
#include <utility>

#include "Application.h"
#include "Exception.h"
#include "RuntimeContext.h"
#include "net/Mode.h"
#include "minecraft/PackProfile.h"
#include "minecraft/DownloadedVersionRegistry.h"
#include "minecraft/update/AssetUpdateTask.h"
#include "minecraft/update/FMLLibrariesTask.h"
#include "minecraft/update/LibrariesTask.h"

namespace {
void cleanupLegacySyntheticProfiles()
{
    const QString instanceDirectory = QDir(APPLICATION->settings()->get("InstanceDir").toString()).absolutePath();
    const QString legacyPath = QDir(instanceDirectory).filePath(".bulk-version-cache");
    const QFileInfo rootInfo(legacyPath);
    if (!rootInfo.exists())
        return;
    if (!rootInfo.isDir() || rootInfo.isSymLink()) {
        qWarning() << "Leaving legacy bulk-version path untouched because it is not a plain directory:" << legacyPath;
        return;
    }

    const QDir root(legacyPath);
    const auto children = root.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    static const QRegularExpression profileName(QStringLiteral("^[0-9a-fA-F]{64}$"));
    for (const QFileInfo& child : children) {
        if (!child.isDir() || child.isSymLink() || !profileName.match(child.fileName()).hasMatch() ||
            !QFileInfo(QDir(child.absoluteFilePath()).filePath("instance.cfg")).isFile() ||
            !QFileInfo(QDir(child.absoluteFilePath()).filePath("mmc-pack.json")).isFile()) {
            qWarning() << "Leaving legacy bulk-version directory untouched because unexpected content was found:" << child.filePath();
            return;
        }
    }

    if (!QDir(legacyPath).removeRecursively())
        qWarning() << "Could not remove obsolete synthetic bulk-version profiles:" << legacyPath;
    else
        qInfo() << "Removed obsolete synthetic bulk-version profiles; shared download caches were left untouched.";
}
}

BulkVersionDownloadTask::BulkVersionDownloadTask(QList<Download> downloads, QObject* parent)
    : Task(parent), m_downloads(std::move(downloads))
{}

bool BulkVersionDownloadTask::canAbort() const { return true; }

void BulkVersionDownloadTask::executeTask()
{
    m_index = 0;
    m_subtaskIndex = -1;
    m_failures.clear();
    if (m_abortRequestedBeforeStart) {
        m_abortRequestedBeforeStart = false;
        emitAborted();
        return;
    }
    m_abortRequested = false;
    cleanupLegacySyntheticProfiles();
    setProgress(0, qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
    startNext();
}

bool BulkVersionDownloadTask::abort()
{
    if (isFinished())
        return false;
    if (!isRunning()) {


        m_abortRequestedBeforeStart = true;
        return true;
    }
    if (m_abortRequested)
        return true;

    m_abortRequested = true;
    const Task::Ptr currentTask = m_currentTask;
    if (currentTask) {


        if (currentTask->canAbort() && currentTask->abort())
            return true;


        if (!isRunning())
            return true;

        setStatus(tr("Cancellation requested"));
        setDetails(tr("Waiting for the current operation to finish safely. No further version downloads will start."));
        return true;
    }

    finishCurrent();
    m_subtasks.clear();
    m_profile.reset();
    emitAborted();
    return true;
}

QString BulkVersionDownloadTask::currentLabel() const
{
    if (m_index < 0 || m_index >= m_downloads.size())
        return QString();
    const auto& download = m_downloads.at(m_index);
    if (download.loaderUid.isEmpty())
        return tr("Minecraft %1").arg(download.minecraftVersion);
    return tr("Minecraft %1, %2 %3").arg(download.minecraftVersion,
                                          download.loaderName.isEmpty() ? download.loaderUid : download.loaderName,
                                          download.loaderVersion);
}

void BulkVersionDownloadTask::startNext()
{
    finishCurrent();
    m_subtasks.clear();
    m_subtaskIndex = -1;
    m_profile.reset();

    if (m_abortRequested) {
        emitAborted();
        return;
    }
    if (m_index >= m_downloads.size()) {
        complete();
        return;
    }

    const auto download = m_downloads.at(m_index);
    setStatus(tr("Preparing %1 (%2 of %3)").arg(currentLabel()).arg(m_index + 1).arg(m_downloads.size()));
    setDetails(tr("Resolving version metadata and its shared download artifacts."));

    RuntimeContext context;
    context.updateFromInstanceSettings(APPLICATION->settings());
    if (context.javaRealArchitecture.isEmpty())
        context.javaRealArchitecture = QSysInfo::currentCpuArchitecture();
    if (context.system.isEmpty())
        context.system = RuntimeContext::currentSystem();

    try {


        m_profile = std::make_unique<PackProfile>(APPLICATION->dataRoot(), context);
        m_profile->buildingFromScratch();
        if (!m_profile->setComponentVersion("net.minecraft", download.minecraftVersion, true)) {
            m_failures.append(tr("%1: unable to select the Minecraft component.").arg(currentLabel()));
            ++m_index;
            startNext();
            return;
        }
        if (!download.loaderUid.isEmpty() && !m_profile->setComponentVersion(download.loaderUid, download.loaderVersion)) {
            m_failures.append(tr("%1: unable to select the modloader component.").arg(currentLabel()));
            ++m_index;
            startNext();
            return;
        }
        m_profile->resolve(Net::Mode::Online, false);
        m_currentTask = m_profile->getCurrentTask();
        if (!m_currentTask) {
            m_failures.append(tr("%1: could not create the metadata resolution task.").arg(currentLabel()));
            ++m_index;
            startNext();
            return;
        }
        startCurrentTask();
    } catch (const Exception& error) {
        m_failures.append(tr("%1: %2").arg(currentLabel(), error.cause()));
        ++m_index;
        startNext();
    } catch (const std::exception& error) {
        m_failures.append(tr("%1: %2").arg(currentLabel(), QString::fromLocal8Bit(error.what())));
        ++m_index;
        startNext();
    }
}

void BulkVersionDownloadTask::startArtifactTasks()
{
    if (!m_profile) {
        taskFailed(tr("The in-memory version profile was lost."));
        return;
    }
    const QString label = currentLabel();
    m_subtasks = {
        makeShared<LibrariesTask>(m_profile.get(), label),
        makeShared<FMLLibrariesTask>(m_profile.get(), label, true),
        makeShared<AssetUpdateTask>(m_profile.get(), label)
    };
    m_subtaskIndex = 0;
    startCurrentTask();
}

void BulkVersionDownloadTask::startCurrentTask()
{
    if (m_abortRequested) {
        finishCurrent();
        m_profile.reset();
        emitAborted();
        return;
    }
    if (!m_currentTask) {
        if (m_subtaskIndex < 0) {
            taskFailed(tr("Could not create the version metadata resolution task."));
            return;
        }
        if (m_subtaskIndex >= m_subtasks.size()) {
            finishCurrent();
            m_profile.reset();
            ++m_index;
            startNext();
            return;
        }
        m_currentTask = m_subtasks.at(m_subtaskIndex);
    }

    const bool resolving = m_subtaskIndex < 0;
    if (resolving) {
        setStatus(tr("Resolving %1").arg(currentLabel()));
    } else {
        const QStringList stageNames{ tr("Downloading libraries"), tr("Downloading legacy Forge libraries"), tr("Downloading assets") };
        setStatus(tr("%1 — %2 of %3").arg(stageNames.value(m_subtaskIndex, tr("Downloading files")))
                      .arg(m_index + 1).arg(m_downloads.size()));
    }
    setDetails(QString());
    connect(m_currentTask.get(), &Task::progress, this, [this](qint64 current, qint64 total) {
        const qint64 localProgress = total > 0 ? qBound<qint64>(0, current * 100 / total, 100) : 0;
        setProgress(static_cast<qint64>(m_index) * 100 + localProgress,
                    qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
    });
    connect(m_currentTask.get(), &Task::status, this, &BulkVersionDownloadTask::setDetails);
    connect(m_currentTask.get(), &Task::details, this, &BulkVersionDownloadTask::setDetails);
    connect(m_currentTask.get(), &Task::succeeded, this, &BulkVersionDownloadTask::taskSucceeded);
    connect(m_currentTask.get(), &Task::failed, this, &BulkVersionDownloadTask::taskFailed);
    connect(m_currentTask.get(), &Task::aborted, this, [this] {
        m_abortRequested = true;
        finishCurrent();
        m_subtasks.clear();
        m_profile.reset();
        emitAborted();
    });
    m_currentTask->start();
}

void BulkVersionDownloadTask::taskSucceeded()
{
    finishCurrent();
    if (m_abortRequested) {
        m_subtasks.clear();
        m_profile.reset();
        emitAborted();
        return;
    }
    if (m_subtaskIndex < 0) {


        startArtifactTasks();
        return;
    }
    ++m_subtaskIndex;
    if (m_subtaskIndex >= m_subtasks.size()) {
        QString registryError;
        if (!DownloadedVersionRegistry::record(m_profile.get(), &registryError)) {
            m_failures.append(tr("%1: downloads completed but local availability could not be verified: %2").arg(currentLabel(), registryError));
        } else {
            emit APPLICATION->downloadedVersionsChanged();
        }
        m_subtasks.clear();
        m_profile.reset();
        setProgress(static_cast<qint64>(m_index + 1) * 100,
                    qMax<qint64>(1, static_cast<qint64>(m_downloads.size()) * 100));
        ++m_index;
        startNext();
        return;
    }
    startCurrentTask();
}

void BulkVersionDownloadTask::taskFailed(const QString& reason)
{
    finishCurrent();
    m_profile.reset();
    m_subtasks.clear();
    if (m_abortRequested) {
        emitAborted();
        return;
    }
    m_failures.append(tr("%1: %2").arg(currentLabel(), reason));
    ++m_index;
    startNext();
}

void BulkVersionDownloadTask::finishCurrent()
{
    if (m_currentTask) {
        disconnect(m_currentTask.get(), nullptr, this, nullptr);
        m_currentTask.reset();
    }
}

void BulkVersionDownloadTask::complete()
{
    finishCurrent();
    m_profile.reset();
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
