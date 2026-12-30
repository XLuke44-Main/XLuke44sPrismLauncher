#include "DownloadedVersionRegistry.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <algorithm>

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/AssetsUtils.h"
#include "minecraft/Component.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/Library.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFilterData.h"
#include "net/HttpMetaCache.h"

namespace {
QString registryPath()
{
    return QDir(APPLICATION->dataRoot()).filePath("downloaded-versions.json");
}

QString storedPath(const QString& path)
{
    const QString absolute = QFileInfo(path).absoluteFilePath();
    const QString relative = QDir::fromNativeSeparators(QDir(APPLICATION->dataRoot()).relativeFilePath(absolute));
    if (!relative.startsWith("../") && relative != "..")
        return QDir::cleanPath(relative);
    return absolute;
}

QString resolvedPath(const QString& path)
{
    QFileInfo info(path);
    if (info.isAbsolute())
        return info.absoluteFilePath();
    return QDir(APPLICATION->dataRoot()).absoluteFilePath(path);
}

bool appendLibraryFiles(const QList<LibraryPtr>& libraries, const RuntimeContext& context, QSet<QString>& files)
{
    for (const auto& library : libraries) {
        if (!library || library->isLocal())
            continue;
        if (library->isNative() && library->getCompatibleNative(context).isNull())
            continue;
        QStringList jar, native, native32, native64;
        library->getApplicableFiles(context, jar, native, native32, native64, QString());
        for (const auto& path : jar + native + native32 + native64)
            files.insert(QFileInfo(QDir(APPLICATION->dataRoot()).absoluteFilePath(path)).absoluteFilePath());
    }
    return true;
}

QJsonObject readRegistry()
{
    QFile file(registryPath());
    if (!file.open(QFile::ReadOnly))
        return {};
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return {};
    return doc.object();
}

QList<QJsonObject> readEntries()
{
    QList<QJsonObject> entries;
    for (const auto value : readRegistry().value("versions").toArray()) {
        if (value.isObject())
            entries.append(value.toObject());
    }
    return entries;
}

QJsonObject readAssetFileRecords()
{
    return readRegistry().value("assetFiles").toObject();
}

bool saveEntries(const QList<QJsonObject>& entries, const QJsonObject& assetFiles)
{
    QJsonArray array;
    for (const auto& entry : entries)
        array.append(entry);
    QJsonObject root;
    root.insert("formatVersion", 2);
    root.insert("versions", array);
    root.insert("assetFiles", assetFiles);
    QSaveFile file(registryPath());
    if (!file.open(QFile::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return file.write(data) == data.size() && file.commit();
}

bool assetIndexFilesAvailable(const QJsonObject& entry, const QJsonObject& assetFiles,
                              QHash<QString, bool>& availabilityCache, QHash<QString, bool>& indexCache)
{
    const QString assetIndexId = entry.value("assetIndex").toString();
    
    if (assetIndexId.isEmpty())
        return true;
    if (indexCache.contains(assetIndexId))
        return indexCache.value(assetIndexId);

    const QString indexPath = QDir(APPLICATION->dataRoot()).filePath("assets/indexes/" + assetIndexId + ".json");
    AssetsIndex index;
    QString error;
    if (!AssetsUtils::loadAssetsIndexJson(assetIndexId, indexPath, index, &error)) {
        indexCache.insert(assetIndexId, false);
        return false;
    }

    bool available = true;
    for (const auto& object : index.objects) {
        const QString path = QFileInfo(QDir(APPLICATION->dataRoot()).absoluteFilePath(object.getLocalPath())).absoluteFilePath();
        const QString key = storedPath(path);
        if (availabilityCache.contains(key)) {
            available = availabilityCache.value(key);
        } else {
            const QJsonValue metadataValue = assetFiles.value(key);
            const QJsonObject metadata = metadataValue.toObject();
            const QFileInfo info(resolvedPath(key));
            available = metadataValue.isObject() && info.exists() && info.isFile() &&
                        info.size() == metadata.value("size").toVariant().toLongLong() &&
                        info.lastModified().toMSecsSinceEpoch() == metadata.value("modified").toVariant().toLongLong();
            availabilityCache.insert(key, available);
        }
        if (!available)
            break;
    }
    indexCache.insert(assetIndexId, available);
    return available;
}

bool entryFilesAvailable(const QJsonObject& entry)
{


    if (entry.value("system").toString() != RuntimeContext::currentSystem())
        return false;
    const auto files = entry.value("files").toArray();
    if (files.isEmpty())
        return false;
    for (const auto value : files) {
        const auto file = value.toObject();
        const QFileInfo info(resolvedPath(file.value("path").toString()));
        if (!info.exists() || !info.isFile() || info.size() != file.value("size").toVariant().toLongLong() ||
            info.lastModified().toMSecsSinceEpoch() != file.value("modified").toVariant().toLongLong())
            return false;
    }
    return true;
}
}

QString DownloadedVersionRegistry::identity(const QString& minecraftVersion, const QString& uid, const QString& version)
{
    return minecraftVersion + QLatin1Char('|') + uid + QLatin1Char('|') + version;
}

bool DownloadedVersionRegistry::record(PackProfile* profile, QString* error)
{
    if (!profile) {
        if (error) *error = QObject::tr("The resolved version profile is unavailable.");
        return false;
    }
    const QString minecraftVersion = profile->getComponentVersion("net.minecraft");
    if (minecraftVersion.isEmpty()) {
        if (error) *error = QObject::tr("The version profile has no Minecraft component.");
        return false;
    }
    auto launchProfile = profile->getProfile();
    if (!launchProfile) {
        if (error) *error = QObject::tr("The resolved version metadata is unavailable.");
        return false;
    }

    QSet<QString> requiredFiles;
    QSet<QString> requiredAssetFiles;
    auto context = profile->runtimeContext();
    QList<LibraryPtr> libraries;
    libraries.append(launchProfile->getLibraries());
    libraries.append(launchProfile->getNativeLibraries());
    libraries.append(launchProfile->getMavenFiles());
    for (const auto& agent : launchProfile->getAgents())
        libraries.append(agent->library());
    libraries.append(launchProfile->getMainJar());
    appendLibraryFiles(libraries, context, requiredFiles);

    const auto assets = launchProfile->getMinecraftAssets();
    if (assets) {
        const QString indexPath = QDir(APPLICATION->dataRoot()).filePath("assets/indexes/" + assets->id + ".json");
        requiredFiles.insert(indexPath);
        AssetsIndex assetIndex;
        QString indexError;
        if (!AssetsUtils::loadAssetsIndexJson(assets->id, indexPath, assetIndex, &indexError)) {
            if (error) *error = QObject::tr("The downloaded asset index is unavailable: %1").arg(indexError);
            return false;
        }
        for (const auto& object : assetIndex.objects)
            requiredAssetFiles.insert(QFileInfo(QDir(APPLICATION->dataRoot()).absoluteFilePath(object.getLocalPath())).absoluteFilePath());
    }

    if (launchProfile->hasTrait("legacyFML") && profile->getComponent("net.minecraftforge")) {
        const auto& mappings = g_VersionFilterData.fmlLibsMapping;
        if (mappings.contains(minecraftVersion)) {
            for (const auto& lib : mappings[minecraftVersion]) {
                auto entry = APPLICATION->metacache()->resolveEntry("fmllibs", lib.filename);
                requiredFiles.insert(entry->getFullPath());
            }
        }
    }

    QList<QJsonObject> current = readEntries();
    QJsonObject assetFileRecords = readAssetFileRecords();
    QStringList identities;
    identities.append(identity(minecraftVersion, "net.minecraft", minecraftVersion));
    static const QSet<QString> loaderUids = {
        "net.minecraftforge", "net.fabricmc.fabric-loader", "org.quiltmc.quilt-loader", "net.neoforged", "com.mumfrey.liteloader"
    };
    for (int i = 0; i < profile->rowCount(); ++i) {
        const auto component = profile->getComponent(static_cast<size_t>(i));
        if (!component || !loaderUids.contains(component->getID()) || component->getVersion().isEmpty())
            continue;
        identities.append(identity(minecraftVersion, component->getID(), component->getVersion()));
    }

    QJsonArray fileArray;
    QList<QString> sortedFiles = requiredFiles.values();
    std::sort(sortedFiles.begin(), sortedFiles.end());
    if (sortedFiles.isEmpty()) {
        if (error) *error = QObject::tr("No required shared-cache artifacts were found for this version.");
        return false;
    }
    for (const auto& path : sortedFiles) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            if (error) *error = QObject::tr("A required downloaded file is missing: %1").arg(path);
            return false;
        }
        QJsonObject file;
        file.insert("path", storedPath(path));
        file.insert("size", static_cast<qint64>(info.size()));
        file.insert("modified", info.lastModified().toMSecsSinceEpoch());
        fileArray.append(file);
    }




    for (const auto& path : requiredAssetFiles) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            if (error) *error = QObject::tr("A required downloaded asset is missing: %1").arg(path);
            return false;
        }
        QJsonObject metadata;
        metadata.insert("size", static_cast<qint64>(info.size()));
        metadata.insert("modified", info.lastModified().toMSecsSinceEpoch());
        assetFileRecords.insert(storedPath(path), metadata);
    }

    for (const auto& id : identities) {
        const int separator1 = id.indexOf('|');
        const int separator2 = id.indexOf('|', separator1 + 1);
        const QString uid = id.mid(separator1 + 1, separator2 - separator1 - 1);
        const QString version = id.mid(separator2 + 1);
        current.erase(std::remove_if(current.begin(), current.end(), [&](const QJsonObject& old) {
            return identity(old.value("minecraft").toString(), old.value("uid").toString(), old.value("version").toString()) == id;
        }), current.end());
        QJsonObject entry;
        entry.insert("minecraft", minecraftVersion);
        entry.insert("uid", uid);
        entry.insert("version", version);
        entry.insert("system", context.system);
        if (assets)
            entry.insert("assetIndex", assets->id);
        entry.insert("files", fileArray);
        current.append(entry);
    }
    if (!saveEntries(current, assetFileRecords)) {
        if (error) *error = QObject::tr("Could not save the downloaded-version registry.");
        return false;
    }
    return true;
}

QSet<QString> DownloadedVersionRegistry::availableIdentities()
{
    QSet<QString> available;
    const auto registry = readRegistry();
    const auto entriesValue = registry.value("versions").toArray();
    const auto assetFiles = registry.value("assetFiles").toObject();
    QHash<QString, bool> assetAvailabilityCache;
    QHash<QString, bool> assetIndexCache;
    for (const auto value : entriesValue) {
        if (!value.isObject())
            continue;
        const auto entry = value.toObject();
        if (!entryFilesAvailable(entry) || !assetIndexFilesAvailable(entry, assetFiles, assetAvailabilityCache, assetIndexCache))
            continue;
        available.insert(identity(entry.value("minecraft").toString(), entry.value("uid").toString(), entry.value("version").toString()));
    }
    return available;
}
