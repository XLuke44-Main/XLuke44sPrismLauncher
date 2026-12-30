/*
 * Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "AtlListModel.h"

#include <Application.h>
#include <BuildConfig.h>
#include <Json.h>

#include "net/ApiDownload.h"
#include "ui/widgets/ProjectItem.h"
#include "modplatform/ModpackInfoCache.h"
#include "StringUtils.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>

namespace Atl {

ListModel::ListModel(QObject* parent) : QAbstractListModel(parent) {}

ListModel::~ListModel() {}

int ListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : modpacks.size();
}

int ListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 1;
}

QVariant ListModel::data(const QModelIndex& index, int role) const
{
    int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid()) {
        return QString("INVALID INDEX %1").arg(pos);
    }

    ATLauncher::IndexedPack pack = modpacks.at(pos);
    switch (role) {
        case Qt::ToolTipRole: {
            if (pack.description.length() > 100) {

                QString edit = pack.description.left(97);
                edit = edit.left(edit.lastIndexOf("<br>")).left(edit.lastIndexOf(" ")).append("...");
                return edit;
            }
            return pack.description;
        }
        case Qt::DecorationRole: {
            if (m_logoMap.contains(pack.safeName)) {
                return (m_logoMap.value(pack.safeName));
            }
            auto icon = APPLICATION->getThemedIcon("atlauncher-placeholder");

            auto url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL + "launcher/images/%1").arg(pack.safeName);
            ((ListModel*)this)->requestLogo(pack.safeName, url);

            return icon;
        }
        case Qt::UserRole: {
            QVariant v;
            v.setValue(pack);
            return v;
        }
        case Qt::DisplayRole:
            return pack.name;
        case Qt::SizeHintRole:
            return QSize(0, 58);

        case UserDataTypes::TITLE:
            return pack.name;
        case UserDataTypes::DESCRIPTION:
            return pack.description;
        case UserDataTypes::SELECTED:
            return false;
        case UserDataTypes::INSTALLED:
            return false;
        default:
            break;
    }

    return {};
}

void ListModel::request()
{
    m_usingCachedResults = false;
    beginResetModel();
    modpacks.clear();
    endResetModel();

    auto netJob = makeShared<NetJob>("Atl::Request", APPLICATION->network());
    auto url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL + "launcher/json/packsnew.json");
    netJob->addNetAction(Net::ApiDownload::makeByteArray(QUrl(url), response));
    jobPtr = netJob;
    jobPtr->start();

    QObject::connect(netJob.get(), &NetJob::succeeded, this, &ListModel::requestFinished);
    QObject::connect(netJob.get(), &NetJob::failed, this, &ListModel::requestFailed);
}

void ListModel::requestFinished()
{
    jobPtr.reset();
    m_usingCachedResults = false;

    QJsonParseError parse_error;
    QJsonDocument doc = QJsonDocument::fromJson(*response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        qWarning() << "Error while parsing JSON response from ATL at " << parse_error.offset << " reason: " << parse_error.errorString();
        qWarning() << *response;
        return;
    }

    QList<ATLauncher::IndexedPack> newList;

    auto packs = doc.array();
    for (auto packRaw : packs) {
        auto packObj = packRaw.toObject();

        ATLauncher::IndexedPack pack;

        try {
            ATLauncher::loadIndexedPack(pack, packObj);
        } catch (const JSONValidationError& e) {
            qDebug() << QString::fromUtf8(*response);
            qWarning() << "Error while reading pack manifest from ATLauncher: " << e.cause();
            return;
        }

        if (pack.versions.length() == 0)
            continue;

        if (pack.type != ATLauncher::PackType::Public)
            continue;

        if (pack.system)
            continue;

        newList.append(pack);
    }

    for (const auto& pack : newList) {
        QJsonArray versions;
        for (const auto& version : pack.versions) {
            QJsonObject item;
            item.insert(QStringLiteral("version"), version.version);
            item.insert(QStringLiteral("minecraft"), version.minecraft);
            versions.append(item);
        }
        QJsonObject metadata;
        metadata.insert(QStringLiteral("packId"), pack.id);
        metadata.insert(QStringLiteral("versions"), versions);
        QJsonObject record;
        record.insert(QStringLiteral("name"), pack.name);
        record.insert(QStringLiteral("description"), pack.description);
        QString detailsHtml = pack.description;
        detailsHtml.replace("\n", "<br>");
        record.insert(QStringLiteral("detailsHtml"), StringUtils::htmlListPatch(detailsHtml));
        record.insert(QStringLiteral("logoName"), pack.safeName);
        record.insert(QStringLiteral("metadata"), metadata);
        ModpackInfoCache::refreshDownloaded(QStringLiteral("atl"), QString::number(pack.id), record);
    }

    beginInsertRows(QModelIndex(), modpacks.size(), modpacks.size() + newList.size() - 1);
    modpacks.append(newList);
    endInsertRows();
}

void ListModel::requestFailed(QString reason)
{
    jobPtr.reset();
    if (!modpacks.isEmpty()) {
        return;
    }

    QList<ATLauncher::IndexedPack> cachedPacks;
    for (const auto& record : ModpackInfoCache::loadAll(QStringLiteral("atl"))) {
        const auto metadata = record.value(QStringLiteral("metadata")).toObject();
        ATLauncher::IndexedPack pack{};
        pack.id = metadata.value(QStringLiteral("packId")).toInt();
        pack.position = 0;
        pack.name = record.value(QStringLiteral("name")).toString();
        pack.type = ATLauncher::PackType::Public;
        pack.system = false;
        pack.description = record.value(QStringLiteral("description")).toString();
        pack.safeName = record.value(QStringLiteral("logoName")).toString();
        for (const auto& versionValue : metadata.value(QStringLiteral("versions")).toArray()) {
            const auto versionObject = versionValue.toObject();
            ATLauncher::IndexedVersion version;
            version.version = versionObject.value(QStringLiteral("version")).toString();
            version.minecraft = versionObject.value(QStringLiteral("minecraft")).toString();
            pack.versions.append(version);
        }
        if (!pack.versions.isEmpty()) {
            cachedPacks.append(pack);
        }
    }
    if (!cachedPacks.isEmpty()) {
        beginResetModel();
        modpacks = cachedPacks;
        endResetModel();
        m_usingCachedResults = true;
    } else {
        qWarning() << "ATLauncher pack index request failed:" << reason;
    }
}

void ListModel::getLogo(const QString& logo, const QString& logoUrl, LogoCallback callback)
{
    auto fullPath = APPLICATION->metacache()->resolveEntry("ATLauncherPacks", QString("logos/%1").arg(logo))->getFullPath();
    if (m_logoMap.contains(logo) || QFileInfo::exists(fullPath)) {
        if (!m_logoMap.contains(logo)) {
            logoLoaded(logo, QIcon(fullPath));
        }
        callback(fullPath);
    } else {
        requestLogo(logo, logoUrl);
    }
}

void ListModel::logoFailed(QString logo)
{
    m_failedLogos.append(logo);
    m_loadingLogos.removeAll(logo);
}

void ListModel::logoLoaded(QString logo, QIcon out)
{
    m_loadingLogos.removeAll(logo);
    m_logoMap.insert(logo, out);

    for (int i = 0; i < modpacks.size(); i++) {
        if (modpacks[i].safeName == logo) {
            emit dataChanged(createIndex(i, 0), createIndex(i, 0), { Qt::DecorationRole });
        }
    }
}

void ListModel::requestLogo(QString file, QString url)
{
    if (m_loadingLogos.contains(file) || m_failedLogos.contains(file)) {
        return;
    }

    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry("ATLauncherPacks", QString("logos/%1").arg(file));
    auto fullPath = entry->getFullPath();
    if (QFileInfo::exists(fullPath)) {
        logoLoaded(file, QIcon(fullPath));
        return;
    }
    auto job = new NetJob(QString("ATLauncher Icon Download %1").arg(file), APPLICATION->network());
    job->addNetAction(Net::ApiDownload::makeCached(QUrl(url), entry));

    QObject::connect(job, &NetJob::succeeded, this, [this, file, fullPath, job] {
        job->deleteLater();
        emit logoLoaded(file, QIcon(fullPath));
        if (waitingCallbacks.contains(file)) {
            waitingCallbacks.value(file)(fullPath);
        }
    });

    QObject::connect(job, &NetJob::failed, this, [this, file, job] {
        job->deleteLater();
        emit logoFailed(file);
    });

    job->start();

    m_loadingLogos.append(file);
}

}   
