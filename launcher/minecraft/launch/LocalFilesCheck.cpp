#include "LocalFilesCheck.h"

#include <QFileInfo>
#include <QDir>

#include "Application.h"
#include "launch/LaunchTask.h"
#include "minecraft/AssetsUtils.h"
#include "minecraft/Library.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFilterData.h"

void LocalFilesCheck::executeTask()
{
    const auto instance = std::dynamic_pointer_cast<MinecraftInstance>(m_parent->instance());
    if (!instance) {
        emitFailed(tr("Instance update failed."));
        return;
    }
    const auto components = instance->getPackProfile();
    const auto profile = components ? components->getProfile() : nullptr;
    if (!profile) {
        emitFailed(tr("Instance update failed."));
        return;
    }

    QStringList missing;
    auto checkLibraries = [&](const QList<LibraryPtr>& libraries, const QString& localPath) {
        for (const auto& library : libraries) {
            if (!library)
                continue;
            QStringList jar, native, native32, native64;
            library->getApplicableFiles(components->runtimeContext(), jar, native, native32, native64, localPath);
            for (const auto& path : jar + native + native32 + native64) {
                const QFileInfo info(QFileInfo(path).isAbsolute() ? path : QDir(APPLICATION->dataRoot()).absoluteFilePath(path));
                if (!info.exists() || !info.isFile())
                    missing.append(info.filePath());
            }
        }
    };

    QList<LibraryPtr> libraries;
    libraries.append(profile->getLibraries());
    libraries.append(profile->getNativeLibraries());
    libraries.append(profile->getMavenFiles());
    for (const auto& agent : profile->getAgents())
        libraries.append(agent->library());
    libraries.append(profile->getMainJar());
    checkLibraries(libraries, instance->getLocalLibraryPath());
    checkLibraries(profile->getJarMods(), instance->jarModsDir());

    if (components->shouldDownloadResources()) {
        const auto assets = profile->getMinecraftAssets();
        if (!assets) {
            missing.append(tr("Minecraft asset-index metadata"));
        } else {
            const QString indexPath = QDir(APPLICATION->dataRoot()).filePath("assets/indexes/" + assets->id + ".json");
            AssetsIndex index;
            QString error;
            if (!AssetsUtils::loadAssetsIndexJson(assets->id, indexPath, index, &error)) {
                missing.append(indexPath);
            } else {
                for (const auto& object : index.objects) {
                    const QString objectPath = QDir(APPLICATION->dataRoot()).absoluteFilePath(object.getLocalPath());
                    const QFileInfo info(objectPath);
                    if (!info.exists() || !info.isFile())
                        missing.append(objectPath);
                }
            }
        }
    }

    if (profile->hasTrait("legacyFML") && components->getComponent("net.minecraftforge")) {
        const QString minecraftVersion = components->getComponentVersion("net.minecraft");
        const auto& mappings = g_VersionFilterData.fmlLibsMapping;
        if (mappings.contains(minecraftVersion)) {
            for (const auto& lib : mappings[minecraftVersion]) {
                const QFileInfo info(QDir(instance->libDir()).filePath(lib.filename));
                if (!info.exists() || !info.isFile())
                    missing.append(info.filePath());
            }
        }
    }

    if (!missing.isEmpty()) {
        const QString message = tr("Instance update failed.");
        emit logLine(message, MessageLevel::Fatal);
        emitFailed(message);
        return;
    }
    emitSucceeded();
}
