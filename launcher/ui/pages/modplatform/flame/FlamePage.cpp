// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "FlamePage.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui_FlamePage.h"

#include <QKeyEvent>

#include "Application.h"
#include "FlameModel.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "StringUtils.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/widgets/ProjectItem.h"

#include "net/ApiDownload.h"
#include "modplatform/ModpackInfoCache.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

FlamePage::FlamePage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::FlamePage), dialog(dialog), m_fetch_progress(this, false)
{
    ui->setupUi(this);
    connect(ui->searchButton, &QPushButton::clicked, this, &FlamePage::triggerSearch);
    ui->searchEdit->installEventFilter(this);
    listModel = new Flame::ListModel(this);
    ui->packView->setModel(listModel);
    connect(listModel, &Flame::ListModel::searchFailed, this, [this](const QString& reason) {
        if (listModel->isUsingCachedResults()) {
            return;
        }
        CustomMessageBox::selectable(
            this, tr("CurseForge request failed"),
            tr("Could not retrieve CurseForge modpacks. Check that a valid API key is configured in Settings > APIs > API Keys.\n\n%1")
                .arg(reason),
            QMessageBox::Critical)
            ->show();
    });

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    m_search_timer.setTimerType(Qt::TimerType::CoarseTimer);
    m_search_timer.setSingleShot(true);

    connect(&m_search_timer, &QTimer::timeout, this, &FlamePage::triggerSearch);

    m_fetch_progress.hideIfInactive(true);
    m_fetch_progress.setFixedHeight(24);
    m_fetch_progress.progressFormat("");

    ui->gridLayout->addWidget(&m_fetch_progress, 2, 0, 1, ui->gridLayout->columnCount());

    ui->sortByBox->addItem(tr("Sort by Featured"));
    ui->sortByBox->addItem(tr("Sort by Popularity"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));
    ui->sortByBox->addItem(tr("Sort by Name"));
    ui->sortByBox->addItem(tr("Sort by Author"));
    ui->sortByBox->addItem(tr("Sort by Total Downloads"));

    connect(ui->sortByBox, SIGNAL(currentIndexChanged(int)), this, SLOT(triggerSearch()));
    connect(ui->packView->selectionModel(), &QItemSelectionModel::currentChanged, this, &FlamePage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this, &FlamePage::onVersionSelectionChanged);

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
    ui->packDescription->setMetaEntry("FlamePacks");
}

FlamePage::~FlamePage()
{
    delete ui;
}

bool FlamePage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->searchEdit && event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Return) {
            triggerSearch();
            keyEvent->accept();
            return true;
        } else {
            if (m_search_timer.isActive())
                m_search_timer.stop();

            m_search_timer.start(350);
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool FlamePage::shouldDisplay() const
{
    return true;
}

void FlamePage::retranslate()
{
    ui->retranslateUi(this);
}

void FlamePage::openedImpl()
{
    suggestCurrent();
    triggerSearch();
}

void FlamePage::triggerSearch()
{
    listModel->searchWithTerm(ui->searchEdit->text(), ui->sortByBox->currentIndex());
    m_fetch_progress.watch(listModel->activeSearchJob().get());
}

void FlamePage::onSelectionChanged(QModelIndex curr, [[maybe_unused]] QModelIndex prev)
{
    ui->versionSelectionBox->clear();

    if (!curr.isValid()) {
        if (isOpened) {
            dialog->setSuggestedPack();
        }
        return;
    }

    current = listModel->data(curr, Qt::UserRole).value<Flame::IndexedPack>();
    m_selected_version_index = -1;
    m_cachedOnly = listModel->isUsingCachedResults();
    m_cachedRecord = ModpackInfoCache::load(QStringLiteral("flame"), QString::number(current.addonId));
    m_cachedDetailsHtml = m_cachedRecord.value(QStringLiteral("detailsHtml")).toString();
    m_detailsHtml = m_cachedDetailsHtml;
    if (!m_cachedDetailsHtml.isEmpty()) {
        ui->packDescription->setHtml(m_cachedDetailsHtml);
        ui->packDescription->flush();
    }
    if (m_cachedOnly) {
        restoreCachedVersions(m_cachedRecord);
        dialog->setSuggestedPack();
        return;
    }

    if (current.versionsLoaded == false) {
        qDebug() << "Loading flame modpack versions";
        auto netJob = new NetJob(QString("Flame::PackVersions(%1)").arg(current.name), APPLICATION->network());
        auto response = std::make_shared<QByteArray>();
        int addonId = current.addonId;
        netJob->addNetAction(
            Net::ApiDownload::makeByteArray(QString("https://api.curseforge.com/v1/mods/%1/files").arg(addonId), response));

        QObject::connect(netJob, &NetJob::succeeded, this, [this, response, addonId, curr] {
            if (addonId != current.addonId) {
                return;   
            }
            QJsonParseError parse_error;
            QJsonDocument doc = QJsonDocument::fromJson(*response, &parse_error);
            if (parse_error.error != QJsonParseError::NoError) {
                const auto reason = tr("CurseForge returned invalid version data: %1").arg(parse_error.errorString());
                CustomMessageBox::selectable(this, tr("CurseForge request failed"), reason, QMessageBox::Critical)->show();
                qWarning() << reason << *response;
                return;
            }
            try {
                auto arr = Json::ensureArray(doc.object(), "data");
                Flame::loadIndexedPackVersions(current, arr);
            } catch (const JSONValidationError& e) {
                const auto reason = tr("Could not read CurseForge versions: %1").arg(e.cause());
                CustomMessageBox::selectable(this, tr("CurseForge request failed"), reason, QMessageBox::Critical)->show();
                qWarning() << reason << *response;
                return;
            }

            for (auto version : current.versions) {
                auto release_type = version.version_type.isValid() ? QString(" [%1]").arg(version.version_type.toString()) : "";
                ui->versionSelectionBox->addItem(QString("%1%2").arg(version.version, release_type), QVariant(version.downloadUrl));
            }

            QVariant current_updated;
            current_updated.setValue(current);

            if (!listModel->setData(curr, current_updated, Qt::UserRole))
                qWarning() << "Failed to cache versions for the current pack!";

            if (current.versionsLoaded && ui->versionSelectionBox->count() < 1) {
                ui->versionSelectionBox->addItem(tr("No version is available!"), -1);
            }
            suggestCurrent();
        });
        QObject::connect(netJob, &NetJob::finished, this, [response, netJob] { netJob->deleteLater(); });
        connect(netJob, &NetJob::failed, this, [this, addonId](const QString& reason) {
            if (addonId != current.addonId) {
                return;
            }
            if (!m_cachedRecord.isEmpty()) {
                m_cachedOnly = true;
                restoreCachedVersions(m_cachedRecord);
            } else {
                CustomMessageBox::selectable(this, tr("CurseForge request failed"), reason, QMessageBox::Critical)->show();
            }
        });
        netJob->start();
    } else {
        for (auto version : current.versions) {
            ui->versionSelectionBox->addItem(version.version, QVariant(version.downloadUrl));
        }

        suggestCurrent();
    }

    if (current.versionsLoaded && ui->versionSelectionBox->count() < 1) {
        ui->versionSelectionBox->addItem(tr("No version is available!"), -1);
    }

    updateUi();
}

void FlamePage::suggestCurrent()
{
    if (!isOpened) {
        return;
    }

    if (m_cachedOnly || listModel->isUsingCachedResults()) {
        dialog->setSuggestedPack();
        return;
    }

    if (m_selected_version_index == -1) {
        dialog->setSuggestedPack();
        return;
    }

    if (m_selected_version_index < 0 || m_selected_version_index >= current.versions.size()) {
        dialog->setSuggestedPack();
        return;
    }

    auto version = current.versions.at(m_selected_version_index);

    QMap<QString, QString> extra_info;
    extra_info.insert("pack_id", QString::number(current.addonId));
    extra_info.insert("pack_version_id", QString::number(version.fileId));

    auto task = new InstanceImportTask(version.downloadUrl, this, std::move(extra_info));
    task->setModpackInfoCache(QStringLiteral("flame"), QString::number(current.addonId), makeCacheRecord());
    ModpackInfoCache::refreshDownloaded(QStringLiteral("flame"), QString::number(current.addonId), makeCacheRecord());
    dialog->setSuggestedPack(current.name, task);
    QString editedLogoName = "curseforge_" + current.logoName;
    listModel->getLogo(current.logoName, current.logoUrl,
                       [this, editedLogoName](QString logo) { dialog->setSuggestedIconFromFile(logo, editedLogoName); });
}

void FlamePage::onVersionSelectionChanged(QString version)
{
    bool is_blocked = false;
    ui->versionSelectionBox->currentData().toInt(&is_blocked);

    if (version.isNull() || version.isEmpty() || is_blocked) {
        m_selected_version_index = -1;
        return;
    }

    m_selected_version_index = ui->versionSelectionBox->currentIndex();

    Q_ASSERT(current.versions.at(m_selected_version_index).downloadUrl == ui->versionSelectionBox->currentData().toString());

    suggestCurrent();
}

void FlamePage::updateUi()
{
    QString text;
    const QString name = current.name;

    if (current.extra.websiteUrl.isEmpty())
        text = name;
    else
        text = "<a href=\"" + current.extra.websiteUrl + "\">" + name + "</a>";
    if (!current.authors.empty()) {
        auto authorToStr = [](const Flame::ModpackAuthor& author) {
            if (author.url.isEmpty()) {
                return author.name;
            }
            return QString("<a href=\"%1\">%2</a>").arg(author.url, author.name);
        };
        QStringList authorStrs;
        for (const auto& author : current.authors) {
            authorStrs.push_back(authorToStr(author));
        }
        text += "<br>" + tr(" by ") + authorStrs.join(", ");
    }

    if (current.extraInfoLoaded) {
        if (!current.extra.issuesUrl.isEmpty() || !current.extra.sourceUrl.isEmpty() || !current.extra.wikiUrl.isEmpty()) {
            text += "<br><br>" + tr("External links:") + "<br>";
        }

        if (!current.extra.issuesUrl.isEmpty())
            text += "- " + tr("Issues: <a href=%1>%1</a>").arg(current.extra.issuesUrl) + "<br>";
        if (!current.extra.wikiUrl.isEmpty())
            text += "- " + tr("Wiki: <a href=%1>%1</a>").arg(current.extra.wikiUrl) + "<br>";
        if (!current.extra.sourceUrl.isEmpty())
            text += "- " + tr("Source code: <a href=%1>%1</a>").arg(current.extra.sourceUrl) + "<br>";
    }

    text += "<hr>";
    if (m_cachedDetailsHtml.isEmpty()) {
        m_detailsHtml = StringUtils::htmlListPatch(text + current.description);
        ui->packDescription->setHtml(m_detailsHtml);
        ui->packDescription->flush();
    } else {
        m_detailsHtml = m_cachedDetailsHtml;
    }
    ModpackInfoCache::refreshDownloaded(QStringLiteral("flame"), QString::number(current.addonId), makeCacheRecord());

    const int addonId = current.addonId;
    const auto response = std::make_shared<QByteArray>();
    auto job = new NetJob(QString("Flame::ModDescription(%1)").arg(addonId), APPLICATION->network());
    job->addNetAction(Net::ApiDownload::makeByteArray(
        QString("https://api.curseforge.com/v1/mods/%1/description").arg(addonId), response));
    connect(job, &NetJob::succeeded, this, [this, addonId, response, text] {
        if (addonId != current.addonId) {
            return;
        }
        QJsonParseError error{};
        const auto document = QJsonDocument::fromJson(*response, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            return;
        }
        const auto fullDescription = document.object().value(QStringLiteral("data")).toString();
        if (fullDescription.isEmpty()) {
            return;
        }
        m_detailsHtml = StringUtils::htmlListPatch(text + fullDescription + current.description);
        m_cachedDetailsHtml = m_detailsHtml;
        ui->packDescription->setHtml(m_detailsHtml);
        ui->packDescription->flush();
        ModpackInfoCache::refreshDownloaded(QStringLiteral("flame"), QString::number(current.addonId), makeCacheRecord());
    });
    connect(job, &NetJob::finished, job, &NetJob::deleteLater);
    job->start();
}

QJsonObject FlamePage::makeCacheRecord() const
{
    QJsonArray authors;
    for (const auto& author : current.authors) {
        QJsonObject item;
        item.insert(QStringLiteral("name"), author.name);
        item.insert(QStringLiteral("url"), author.url);
        authors.append(item);
    }

    QJsonArray versions;
    for (const auto& version : current.versions) {
        QJsonObject item;
        item.insert(QStringLiteral("fileId"), version.fileId);
        item.insert(QStringLiteral("version"), version.version);
        item.insert(QStringLiteral("versionType"), version.version_type.toString());
        item.insert(QStringLiteral("minecraftVersion"), version.mcVersion);
        item.insert(QStringLiteral("downloadUrl"), version.downloadUrl);
        versions.append(item);
    }

    QJsonObject extra;
    extra.insert(QStringLiteral("websiteUrl"), current.extra.websiteUrl);
    extra.insert(QStringLiteral("wikiUrl"), current.extra.wikiUrl);
    extra.insert(QStringLiteral("issuesUrl"), current.extra.issuesUrl);
    extra.insert(QStringLiteral("sourceUrl"), current.extra.sourceUrl);

    QJsonObject metadata;
    metadata.insert(QStringLiteral("authors"), authors);
    metadata.insert(QStringLiteral("versions"), versions);
    metadata.insert(QStringLiteral("versionsLoaded"), current.versionsLoaded);
    metadata.insert(QStringLiteral("extraInfoLoaded"), current.extraInfoLoaded);
    metadata.insert(QStringLiteral("extra"), extra);
    metadata.insert(QStringLiteral("selectedVersionIndex"), m_selected_version_index);

    QJsonObject record;
    record.insert(QStringLiteral("name"), current.name);
    record.insert(QStringLiteral("author"), authors.isEmpty() ? QString() : authors.first().toObject().value(QStringLiteral("name")).toString());
    record.insert(QStringLiteral("description"), current.description);
    record.insert(QStringLiteral("detailsHtml"), m_detailsHtml.isEmpty() ? m_cachedDetailsHtml : m_detailsHtml);
    record.insert(QStringLiteral("logoName"), current.logoName);
    record.insert(QStringLiteral("logoUrl"), current.logoUrl);
    record.insert(QStringLiteral("version"), m_selected_version_index >= 0 && m_selected_version_index < current.versions.size()
                                                     ? current.versions.at(m_selected_version_index).version
                                                     : QString());
    record.insert(QStringLiteral("metadata"), metadata);
    return record;
}

void FlamePage::restoreCachedVersions(const QJsonObject& record)
{
    current.versions.clear();
    const auto metadata = record.value(QStringLiteral("metadata")).toObject();
    const auto versions = metadata.value(QStringLiteral("versions")).toArray();
    for (const auto& value : versions) {
        const auto item = value.toObject();
        Flame::IndexedVersion version;
        version.addonId = current.addonId;
        version.fileId = item.value(QStringLiteral("fileId")).toInt();
        version.version = item.value(QStringLiteral("version")).toString();
        version.version_type = ModPlatform::IndexedVersionType(item.value(QStringLiteral("versionType")).toString());
        version.mcVersion = item.value(QStringLiteral("minecraftVersion")).toString();
        version.downloadUrl = item.value(QStringLiteral("downloadUrl")).toString();
        current.versions.append(version);
    }
    current.versionsLoaded = !current.versions.isEmpty();
    for (const auto& version : current.versions) {
        const auto releaseType = version.version_type.isValid() ? QString(" [%1]").arg(version.version_type.toString()) : QString();
        ui->versionSelectionBox->addItem(QString("%1%2").arg(version.version, releaseType), version.downloadUrl);
    }
}
