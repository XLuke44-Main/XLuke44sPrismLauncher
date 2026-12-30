// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Copyright 2021-2022 kb1000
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

#include "ModrinthPage.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui_ModrinthPage.h"

#include "ModrinthModel.h"

#include "BuildConfig.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "Markdown.h"
#include "StringUtils.h"

#include "ui/widgets/ProjectItem.h"

#include "net/ApiDownload.h"
#include "modplatform/ModpackInfoCache.h"

#include <QComboBox>
#include <QKeyEvent>
#include <QPushButton>
#include <QJsonArray>
#include <QJsonObject>

ModrinthPage::ModrinthPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::ModrinthPage), dialog(dialog), m_fetch_progress(this, false)
{
    ui->setupUi(this);

    connect(ui->searchButton, &QPushButton::clicked, this, &ModrinthPage::triggerSearch);
    ui->searchEdit->installEventFilter(this);
    m_model = new Modrinth::ModpackListModel(this);
    ui->packView->setModel(m_model);

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    m_search_timer.setTimerType(Qt::TimerType::CoarseTimer);
    m_search_timer.setSingleShot(true);

    connect(&m_search_timer, &QTimer::timeout, this, &ModrinthPage::triggerSearch);

    m_fetch_progress.hideIfInactive(true);
    m_fetch_progress.setFixedHeight(24);
    m_fetch_progress.progressFormat("");

    ui->gridLayout->addWidget(&m_fetch_progress, 2, 0, 1, ui->gridLayout->columnCount());

    ui->sortByBox->addItem(tr("Sort by Relevance"));
    ui->sortByBox->addItem(tr("Sort by Total Downloads"));
    ui->sortByBox->addItem(tr("Sort by Follows"));
    ui->sortByBox->addItem(tr("Sort by Newest"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));

    connect(ui->sortByBox, SIGNAL(currentIndexChanged(int)), this, SLOT(triggerSearch()));
    connect(ui->packView->selectionModel(), &QItemSelectionModel::currentChanged, this, &ModrinthPage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this, &ModrinthPage::onVersionSelectionChanged);

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
    ui->packDescription->setMetaEntry(metaEntryBase());
}

ModrinthPage::~ModrinthPage()
{
    delete ui;
}

void ModrinthPage::retranslate()
{
    ui->retranslateUi(this);
}

void ModrinthPage::openedImpl()
{
    BasePage::openedImpl();
    triggerSearch();
}

bool ModrinthPage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->searchEdit && event->type() == QEvent::KeyPress) {
        auto* keyEvent = reinterpret_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Return) {
            this->triggerSearch();
            keyEvent->accept();
            return true;
        } else {
            if (m_search_timer.isActive())
                m_search_timer.stop();

            m_search_timer.start(350);
        }
    }
    return QObject::eventFilter(watched, event);
}

void ModrinthPage::onSelectionChanged(QModelIndex curr, [[maybe_unused]] QModelIndex prev)
{
    ui->versionSelectionBox->clear();

    if (!curr.isValid()) {
        if (isOpened) {
            dialog->setSuggestedPack();
        }
        return;
    }

    current = m_model->data(curr, Qt::UserRole).value<Modrinth::Modpack>();
    selectedVersion.clear();
    m_cachedOnly = m_model->isUsingCachedResults();
    m_cachedRecord = ModpackInfoCache::load(QStringLiteral("modrinth"), current.id);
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
    auto name = current.name;

    if (!current.extraInfoLoaded) {
        qDebug() << "Loading modrinth modpack information";

        auto netJob = new NetJob(QString("Modrinth::PackInformation(%1)").arg(current.name), APPLICATION->network());
        auto response = std::make_shared<QByteArray>();

        QString id = current.id;

        netJob->addNetAction(Net::ApiDownload::makeByteArray(QString("%1/project/%2").arg(BuildConfig.MODRINTH_PROD_URL, id), response));

        QObject::connect(netJob, &NetJob::succeeded, this, [this, response, id, curr] {
            if (id != current.id) {
                return;   
            }

            QJsonParseError parse_error;
            QJsonDocument doc = QJsonDocument::fromJson(*response, &parse_error);
            if (parse_error.error != QJsonParseError::NoError) {
                qWarning() << "Error while parsing JSON response from Modrinth at " << parse_error.offset
                           << " reason: " << parse_error.errorString();
                qWarning() << *response;
                return;
            }

            auto obj = Json::requireObject(doc);

            try {
                Modrinth::loadIndexedInfo(current, obj);
            } catch (const JSONValidationError& e) {
                qDebug() << *response;
                qWarning() << "Error while reading modrinth modpack version: " << e.cause();
            }

            updateUI();

            QVariant current_updated;
            current_updated.setValue(current);

            if (!m_model->setData(curr, current_updated, Qt::UserRole))
                qWarning() << "Failed to cache extra info for the current pack!";

            suggestCurrent();
        });
        QObject::connect(netJob, &NetJob::finished, this, [response, netJob] { netJob->deleteLater(); });
        connect(netJob, &NetJob::failed, this, [this, id](QString reason) {
            if (id == current.id && m_cachedDetailsHtml.isEmpty()) {
                CustomMessageBox::selectable(this, tr("Error"), reason, QMessageBox::Critical)->exec();
            }
        });
        netJob->start();
    } else
        updateUI();

    if (!current.versionsLoaded) {
        qDebug() << "Loading modrinth modpack versions";

        auto netJob = new NetJob(QString("Modrinth::PackVersions(%1)").arg(current.name), APPLICATION->network());
        auto response = std::make_shared<QByteArray>();

        QString id = current.id;

        netJob->addNetAction(
            Net::ApiDownload::makeByteArray(QString("%1/project/%2/version").arg(BuildConfig.MODRINTH_PROD_URL, id), response));

        QObject::connect(netJob, &NetJob::succeeded, this, [this, response, id, curr] {
            if (id != current.id) {
                return;   
            }

            QJsonParseError parse_error;
            QJsonDocument doc = QJsonDocument::fromJson(*response, &parse_error);
            if (parse_error.error != QJsonParseError::NoError) {
                qWarning() << "Error while parsing JSON response from Modrinth at " << parse_error.offset
                           << " reason: " << parse_error.errorString();
                qWarning() << *response;
                return;
            }

            try {
                Modrinth::loadIndexedVersions(current, doc);
            } catch (const JSONValidationError& e) {
                qDebug() << *response;
                qWarning() << "Error while reading modrinth modpack version: " << e.cause();
            }
            for (auto version : current.versions) {
                auto release_type = version.version_type.isValid() ? QString(" [%1]").arg(version.version_type.toString()) : "";
                if (!version.name.contains(version.version))
                    ui->versionSelectionBox->addItem(QString("%1 — %2%3").arg(version.name, version.version, release_type),
                                                     QVariant(version.id));
                else
                    ui->versionSelectionBox->addItem(QString("%1%2").arg(version.name, release_type), QVariant(version.id));
            }

            QVariant current_updated;
            current_updated.setValue(current);

            if (!m_model->setData(curr, current_updated, Qt::UserRole))
                qWarning() << "Failed to cache versions for the current pack!";

            suggestCurrent();
        });
        QObject::connect(netJob, &NetJob::finished, this, [response, netJob] { netJob->deleteLater(); });
        connect(netJob, &NetJob::failed, this, [this, id](QString reason) {
            if (id == current.id) {
                if (!m_cachedRecord.isEmpty()) {
                    m_cachedOnly = true;
                    restoreCachedVersions(m_cachedRecord);
                } else {
                    CustomMessageBox::selectable(this, tr("Error"), reason, QMessageBox::Critical)->exec();
                }
            }
        });
        netJob->start();

    } else {
        for (auto version : current.versions) {
            if (!version.name.contains(version.version))
                ui->versionSelectionBox->addItem(QString("%1 - %2").arg(version.name, version.version), QVariant(version.id));
            else
                ui->versionSelectionBox->addItem(version.name, QVariant(version.id));
        }

        suggestCurrent();
    }
}

void ModrinthPage::updateUI()
{
    QString text = "";

    if (current.extra.projectUrl.isEmpty())
        text = current.name;
    else
        text = "<a href=\"" + current.extra.projectUrl + "\">" + current.name + "</a>";

    text += "<br>" + tr(" by ") + QString("<a href=%1>%2</a>").arg(std::get<1>(current.author).toString(), std::get<0>(current.author));

    if (current.extraInfoLoaded) {
        if (current.extra.status == "archived") {
            text += "<br><br>" + tr("<b>This project has been archived. It will not receive any further updates unless the author decides "
                                    "to unarchive the project.</b>");
        }

        if (!current.extra.donate.isEmpty()) {
            text += "<br><br>" + tr("Donate information: ");
            auto donateToStr = [](Modrinth::DonationData& donate) -> QString {
                return QString("<a href=\"%1\">%2</a>").arg(donate.url, donate.platform);
            };
            QStringList donates;
            for (auto& donate : current.extra.donate) {
                donates.append(donateToStr(donate));
            }
            text += donates.join(", ");
        }

        if (!current.extra.issuesUrl.isEmpty() || !current.extra.sourceUrl.isEmpty() || !current.extra.wikiUrl.isEmpty() ||
            !current.extra.discordUrl.isEmpty()) {
            text += "<br><br>" + tr("External links:") + "<br>";
        }

        if (!current.extra.issuesUrl.isEmpty())
            text += "- " + tr("Issues: <a href=%1>%1</a>").arg(current.extra.issuesUrl) + "<br>";
        if (!current.extra.wikiUrl.isEmpty())
            text += "- " + tr("Wiki: <a href=%1>%1</a>").arg(current.extra.wikiUrl) + "<br>";
        if (!current.extra.sourceUrl.isEmpty())
            text += "- " + tr("Source code: <a href=%1>%1</a>").arg(current.extra.sourceUrl) + "<br>";
        if (!current.extra.discordUrl.isEmpty())
            text += "- " + tr("Discord: <a href=%1>%1</a>").arg(current.extra.discordUrl) + "<br>";
    }

    text += "<hr>";

    text += markdownToHTML(current.extra.body.toUtf8());

    m_detailsHtml = StringUtils::htmlListPatch(text + current.description);
    ui->packDescription->setHtml(m_detailsHtml);
    ui->packDescription->flush();
    if (!current.id.isEmpty()) {
        ModpackInfoCache::refreshDownloaded(QStringLiteral("modrinth"), current.id, makeCacheRecord());
    }
}

QJsonObject ModrinthPage::makeCacheRecord() const
{
    QJsonArray versions;
    for (const auto& version : current.versions) {
        QJsonObject item;
        item.insert(QStringLiteral("name"), version.name);
        item.insert(QStringLiteral("version"), version.version);
        item.insert(QStringLiteral("versionType"), version.version_type.toString());
        item.insert(QStringLiteral("changelog"), version.changelog);
        item.insert(QStringLiteral("id"), version.id);
        item.insert(QStringLiteral("projectId"), version.project_id);
        item.insert(QStringLiteral("date"), version.date);
        item.insert(QStringLiteral("downloadUrl"), version.download_url);
        versions.append(item);
    }

    QJsonArray donations;
    for (const auto& donation : current.extra.donate) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), donation.id);
        item.insert(QStringLiteral("platform"), donation.platform);
        item.insert(QStringLiteral("url"), donation.url);
        donations.append(item);
    }

    QJsonObject extra;
    extra.insert(QStringLiteral("body"), current.extra.body);
    extra.insert(QStringLiteral("projectUrl"), current.extra.projectUrl);
    extra.insert(QStringLiteral("issuesUrl"), current.extra.issuesUrl);
    extra.insert(QStringLiteral("sourceUrl"), current.extra.sourceUrl);
    extra.insert(QStringLiteral("wikiUrl"), current.extra.wikiUrl);
    extra.insert(QStringLiteral("discordUrl"), current.extra.discordUrl);
    extra.insert(QStringLiteral("status"), current.extra.status);
    extra.insert(QStringLiteral("donations"), donations);

    QJsonObject metadata;
    metadata.insert(QStringLiteral("versions"), versions);
    metadata.insert(QStringLiteral("versionsLoaded"), current.versionsLoaded);
    metadata.insert(QStringLiteral("extraInfoLoaded"), current.extraInfoLoaded);
    metadata.insert(QStringLiteral("extra"), extra);
    metadata.insert(QStringLiteral("selectedVersion"), selectedVersion);

    QJsonObject record;
    record.insert(QStringLiteral("name"), current.name);
    record.insert(QStringLiteral("author"), std::get<0>(current.author));
    record.insert(QStringLiteral("authorUrl"), std::get<1>(current.author).toString());
    record.insert(QStringLiteral("description"), current.description);
    QString detailsHtml = m_detailsHtml.isEmpty() ? m_cachedDetailsHtml : m_detailsHtml;
    if (detailsHtml.isEmpty() && !current.name.isEmpty()) {
        detailsHtml = StringUtils::htmlListPatch(current.name.toHtmlEscaped() + QStringLiteral("<br>") +
                                                 std::get<0>(current.author).toHtmlEscaped() + QStringLiteral("<hr>") +
                                                 current.description);
    }
    record.insert(QStringLiteral("detailsHtml"), detailsHtml);
    record.insert(QStringLiteral("logoName"), current.iconName);
    record.insert(QStringLiteral("logoUrl"), current.iconUrl.toString());
    record.insert(QStringLiteral("version"), selectedVersion);
    record.insert(QStringLiteral("metadata"), metadata);
    return record;
}

void ModrinthPage::restoreCachedVersions(const QJsonObject& record)
{
    current.versions.clear();
    const auto metadata = record.value(QStringLiteral("metadata")).toObject();
    const auto versions = metadata.value(QStringLiteral("versions")).toArray();
    for (const auto& value : versions) {
        const auto item = value.toObject();
        Modrinth::ModpackVersion version;
        version.name = item.value(QStringLiteral("name")).toString();
        version.version = item.value(QStringLiteral("version")).toString();
        version.version_type = ModPlatform::IndexedVersionType(item.value(QStringLiteral("versionType")).toString());
        version.changelog = item.value(QStringLiteral("changelog")).toString();
        version.id = item.value(QStringLiteral("id")).toString();
        version.project_id = item.value(QStringLiteral("projectId")).toString();
        version.date = item.value(QStringLiteral("date")).toString();
        version.download_url = item.value(QStringLiteral("downloadUrl")).toString();
        current.versions.append(version);
    }
    current.versionsLoaded = !current.versions.isEmpty();
    for (const auto& version : current.versions) {
        const auto releaseType = version.version_type.isValid() ? QString(" [%1]").arg(version.version_type.toString()) : QString();
        const auto label = !version.name.contains(version.version)
                               ? QString("%1 — %2%3").arg(version.name, version.version, releaseType)
                               : QString("%1%2").arg(version.name, releaseType);
        ui->versionSelectionBox->addItem(label, version.id);
    }
}

void ModrinthPage::suggestCurrent()
{
    if (!isOpened) {
        return;
    }

    if (m_cachedOnly || m_model->isUsingCachedResults()) {
        dialog->setSuggestedPack();
        return;
    }

    if (selectedVersion.isEmpty()) {
        dialog->setSuggestedPack();
        return;
    }

    for (auto& ver : current.versions) {
        if (ver.id == selectedVersion) {
            QMap<QString, QString> extra_info;
            extra_info.insert("pack_id", current.id);
            extra_info.insert("pack_version_id", ver.id);

            auto task = new InstanceImportTask(ver.download_url, this, std::move(extra_info));
            task->setModpackInfoCache(QStringLiteral("modrinth"), current.id, makeCacheRecord());
            ModpackInfoCache::refreshDownloaded(QStringLiteral("modrinth"), current.id, makeCacheRecord());
            dialog->setSuggestedPack(current.name, ver.version, task);
            auto iconName = current.iconName;
            m_model->getLogo(iconName, current.iconUrl.toString(),
                             [this, iconName](QString logo) { dialog->setSuggestedIconFromFile(logo, iconName); });

            break;
        }
    }
}

void ModrinthPage::triggerSearch()
{
    m_model->searchWithTerm(ui->searchEdit->text(), ui->sortByBox->currentIndex());
    m_fetch_progress.watch(m_model->activeSearchJob().get());
}

void ModrinthPage::onVersionSelectionChanged(QString version)
{
    if (version.isNull() || version.isEmpty()) {
        selectedVersion = "";
        return;
    }
    selectedVersion = ui->versionSelectionBox->currentData().toString();
    suggestCurrent();
}
