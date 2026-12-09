// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2021-2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "TechnicPage.h"
#include "InstanceTask.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/widgets/ProjectItem.h"
#include "ui_TechnicPage.h"

#include <QKeyEvent>

#include "ui/dialogs/NewInstanceDialog.h"

#include "BuildConfig.h"
#include "Json.h"
#include "StringUtils.h"
#include "TechnicModel.h"
#include "modplatform/technic/SingleZipPackInstallTask.h"
#include "modplatform/technic/SolderPackInstallTask.h"

#include "Application.h"
#include "modplatform/technic/SolderPackManifest.h"

#include "net/ApiDownload.h"
#include "modplatform/ModpackInfoCache.h"

#include <QJsonArray>
#include <QJsonObject>

TechnicPage::TechnicPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::TechnicPage), dialog(dialog), m_fetch_progress(this, false)
{
    ui->setupUi(this);
    connect(ui->searchButton, &QPushButton::clicked, this, &TechnicPage::triggerSearch);
    ui->searchEdit->installEventFilter(this);
    model = new Technic::ListModel(this);
    ui->packView->setModel(model);

    m_search_timer.setTimerType(Qt::TimerType::CoarseTimer);
    m_search_timer.setSingleShot(true);

    connect(&m_search_timer, &QTimer::timeout, this, &TechnicPage::triggerSearch);

    m_fetch_progress.hideIfInactive(true);
    m_fetch_progress.setFixedHeight(24);
    m_fetch_progress.progressFormat("");

    ui->gridLayout->addWidget(&m_fetch_progress, 2, 0, 1, ui->gridLayout->columnCount());

    connect(ui->packView->selectionModel(), &QItemSelectionModel::currentChanged, this, &TechnicPage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this, &TechnicPage::onVersionSelectionChanged);

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
}

bool TechnicPage::eventFilter(QObject* watched, QEvent* event)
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

TechnicPage::~TechnicPage()
{
    delete ui;
}

bool TechnicPage::shouldDisplay() const
{
    return true;
}

void TechnicPage::retranslate()
{
    ui->retranslateUi(this);
}

void TechnicPage::openedImpl()
{
    suggestCurrent();
    triggerSearch();
}

void TechnicPage::triggerSearch()
{
    model->searchWithTerm(ui->searchEdit->text());
    m_fetch_progress.watch(model->activeSearchJob().get());
}

void TechnicPage::onSelectionChanged(QModelIndex first, [[maybe_unused]] QModelIndex second)
{
    ui->versionSelectionBox->clear();

    if (!first.isValid()) {
        if (isOpened) {
            dialog->setSuggestedPack();
        }
        return;
    }

    current = model->data(first, Qt::UserRole).value<Technic::Modpack>();
    m_cachedOnly = model->isUsingCachedResults();
    m_cachedRecord = ModpackInfoCache::load(QStringLiteral("technic"), current.slug);
    if (!m_cachedRecord.isEmpty()) {
        m_detailsHtml = m_cachedRecord.value(QStringLiteral("detailsHtml")).toString();
        if (!m_detailsHtml.isEmpty()) {
            ui->packDescription->setHtml(m_detailsHtml);
        }
    }
    suggestCurrent();
}

void TechnicPage::suggestCurrent()
{
    if (!isOpened) {
        return;
    }
    if (current.broken) {
        dialog->setSuggestedPack();
        return;
    }

    QString editedLogoName = "technic_" + current.logoName;
    model->getLogo(current.logoName, current.logoUrl,
                   [this, editedLogoName](QString logo) { dialog->setSuggestedIconFromFile(logo, editedLogoName); });

    if (current.metadataLoaded) {
        metadataLoaded();
        return;
    }

    auto netJob = makeShared<NetJob>(QString("Technic::PackMeta(%1)").arg(current.name), APPLICATION->network());
    QString slug = current.slug;
    netJob->addNetAction(Net::ApiDownload::makeByteArray(
        QString("%1modpack/%2?build=%3").arg(BuildConfig.TECHNIC_API_BASE_URL, slug, BuildConfig.TECHNIC_API_BUILD), response));
    QObject::connect(netJob.get(), &NetJob::succeeded, this, [this, slug] {
        jobPtr.reset();

        if (current.slug != slug) {
            return;
        }

        QJsonParseError parse_error{};
        QJsonDocument doc = QJsonDocument::fromJson(*response, &parse_error);
        QJsonObject obj = doc.object();
        if (parse_error.error != QJsonParseError::NoError) {
            qWarning() << "Error while parsing JSON response from Technic at " << parse_error.offset
                       << " reason: " << parse_error.errorString();
            qWarning() << *response;
            return;
        }
        if (!obj.contains("url")) {
            qWarning() << "Json doesn't contain an url key";
            return;
        }
        QJsonValueRef url = obj["url"];
        if (url.isString()) {
            current.url = url.toString();
        } else {
            if (!obj.contains("solder")) {
                qWarning() << "Json doesn't contain a valid url or solder key";
                return;
            }
            QJsonValueRef solderUrl = obj["solder"];
            if (solderUrl.isString()) {
                current.url = solderUrl.toString();
                current.isSolder = true;
            } else {
                qWarning() << "Json doesn't contain a valid url or solder key";
                return;
            }
        }

        current.minecraftVersion = Json::ensureString(obj, "minecraft", QString(), "__placeholder__");
        current.websiteUrl = Json::ensureString(obj, "platformUrl", QString(), "__placeholder__");
        current.author = Json::ensureString(obj, "user", QString(), "__placeholder__");
        current.description = Json::ensureString(obj, "description", QString(), "__placeholder__");
        current.currentVersion = Json::ensureString(obj, "version", QString(), "__placeholder__");
        current.metadataLoaded = true;

        metadataLoaded();
    });
    connect(netJob.get(), &NetJob::failed, this, [this, slug](QString reason) {
        if (current.slug != slug) {
            jobPtr.reset();
            return;
        }
        jobPtr.reset();
        const auto cached = ModpackInfoCache::load(QStringLiteral("technic"), slug);
        if (cached.isEmpty()) {
            CustomMessageBox::selectable(this, tr("Error"), reason, QMessageBox::Critical)->exec();
            return;
        }
        m_cachedOnly = true;
        const auto metadata = cached.value(QStringLiteral("metadata")).toObject();
        current.url = metadata.value(QStringLiteral("url")).toString();
        current.isSolder = metadata.value(QStringLiteral("isSolder")).toBool();
        current.minecraftVersion = metadata.value(QStringLiteral("minecraftVersion")).toString();
        current.websiteUrl = metadata.value(QStringLiteral("websiteUrl")).toString();
        current.author = cached.value(QStringLiteral("author")).toString();
        current.description = cached.value(QStringLiteral("description")).toString();
        current.currentVersion = metadata.value(QStringLiteral("currentVersion")).toString();
        current.recommended = metadata.value(QStringLiteral("recommended")).toString();
        current.metadataLoaded = true;
        current.versionsLoaded = true;
        current.versions.clear();
        const QJsonArray versions = metadata.value(QStringLiteral("versions")).toArray();
        for (int i = 0; i < versions.size(); ++i) {
            current.versions.append(versions.at(i).toString());
        }
        m_cachedRecord = cached;
        m_detailsHtml = cached.value(QStringLiteral("detailsHtml")).toString();
        metadataLoaded();
    });

    jobPtr = netJob;
    jobPtr->start();
}

void TechnicPage::metadataLoaded()
{
    QString text = "";
    QString name = current.name;

    if (current.websiteUrl.isEmpty())
        text = name.toHtmlEscaped();
    else
        text = "<a href=\"" + current.websiteUrl.toHtmlEscaped() + "\">" + name.toHtmlEscaped() + "</a>";

    if (!current.author.isEmpty()) {
        text += "<br>" + tr(" by ") + current.author.toHtmlEscaped();
    }

    text += "<br><br>";

    m_detailsHtml = StringUtils::htmlListPatch(text + current.description);
    ui->packDescription->setHtml(m_detailsHtml);
    ModpackInfoCache::refreshDownloaded(QStringLiteral("technic"), current.slug, makeCacheRecord());

    if (current.isSolder) {
        while (current.url.endsWith('/'))
            current.url.chop(1);
    }

    if (!current.isSolder) {

        ui->versionSelectionBox->addItem(current.currentVersion);
    } else if (current.versionsLoaded) {

        for (auto i = current.versions.size(); i--;) {
            ui->versionSelectionBox->addItem(current.versions.at(i));
        }
        ui->versionSelectionBox->setCurrentText(current.recommended);
    } else {

        ui->versionSelectionBox->addItem(current.currentVersion);

        auto netJob = makeShared<NetJob>(QString("Technic::SolderMeta(%1)").arg(current.name), APPLICATION->network());
        auto url = QString("%1/modpack/%2").arg(current.url, current.slug);
        netJob->addNetAction(Net::ApiDownload::makeByteArray(QUrl(url), response));

        QObject::connect(netJob.get(), &NetJob::succeeded, this, &TechnicPage::onSolderLoaded);
        connect(netJob.get(), &NetJob::failed, this, [this](QString reason) {
            jobPtr.reset();
            current.versionsLoaded = true;
            current.versions.clear();
            const auto metadata = m_cachedRecord.value(QStringLiteral("metadata")).toObject();
            const QJsonArray versions = metadata.value(QStringLiteral("versions")).toArray();
            for (int i = 0; i < versions.size(); ++i) {
                current.versions.append(versions.at(i).toString());
            }
            if (current.versions.isEmpty() && !current.currentVersion.isEmpty()) {
                current.versions.append(current.currentVersion);
            }
            m_cachedOnly = true;
            ui->versionSelectionBox->clear();
            for (const auto& version : current.versions) {
                ui->versionSelectionBox->addItem(version);
            }
            dialog->setSuggestedPack();
            if (m_cachedRecord.isEmpty()) {
                CustomMessageBox::selectable(this, tr("Error"), reason, QMessageBox::Critical)->show();
            }
        });

        jobPtr = netJob;
        jobPtr->start();
    }

    selectVersion();
}

void TechnicPage::selectVersion()
{
    if (!isOpened) {
        return;
    }
    if (current.broken) {
        dialog->setSuggestedPack();
        return;
    }

    if (m_cachedOnly || model->isUsingCachedResults()) {
        dialog->setSuggestedPack();
        return;
    }
    InstanceTask* task = nullptr;
    if (!current.isSolder) {
        task = new Technic::SingleZipPackInstallTask(current.url, current.minecraftVersion);
    } else {
        task = new Technic::SolderPackInstallTask(APPLICATION->network(), current.url, current.slug, selectedVersion, current.minecraftVersion);
    }
    task->setModpackInfoCache(QStringLiteral("technic"), current.slug, makeCacheRecord());
    ModpackInfoCache::refreshDownloaded(QStringLiteral("technic"), current.slug, makeCacheRecord());
    dialog->setSuggestedPack(current.name, selectedVersion, task);
}

QJsonObject TechnicPage::makeCacheRecord() const
{
    QJsonArray versions;
    for (const auto& version : current.versions) {
        versions.append(version);
    }
    QJsonObject metadata;
    metadata.insert(QStringLiteral("url"), current.url);
    metadata.insert(QStringLiteral("isSolder"), current.isSolder);
    metadata.insert(QStringLiteral("minecraftVersion"), current.minecraftVersion);
    metadata.insert(QStringLiteral("websiteUrl"), current.websiteUrl);
    metadata.insert(QStringLiteral("currentVersion"), current.currentVersion);
    metadata.insert(QStringLiteral("recommended"), current.recommended);
    metadata.insert(QStringLiteral("versions"), versions);
    metadata.insert(QStringLiteral("selectedVersion"), selectedVersion);

    QJsonObject record;
    record.insert(QStringLiteral("name"), current.name);
    record.insert(QStringLiteral("author"), current.author);
    record.insert(QStringLiteral("description"), current.description);
    record.insert(QStringLiteral("detailsHtml"), m_detailsHtml);
    record.insert(QStringLiteral("logoName"), current.logoName);
    record.insert(QStringLiteral("logoUrl"), current.logoUrl);
    record.insert(QStringLiteral("version"), selectedVersion);
    record.insert(QStringLiteral("metadata"), metadata);
    return record;
}

void TechnicPage::onSolderLoaded()
{
    jobPtr.reset();

    auto fallback = [this]() {
        current.versionsLoaded = true;
        current.versions.clear();
        const auto metadata = m_cachedRecord.value(QStringLiteral("metadata")).toObject();
        const auto cachedVersions = metadata.value(QStringLiteral("versions")).toArray();
        for (const auto& version : cachedVersions) {
            current.versions.append(version.toString());
        }
        if (current.versions.isEmpty() && !current.currentVersion.isEmpty()) {
            current.versions.append(current.currentVersion);
        }
        m_cachedOnly = true;
        ui->versionSelectionBox->clear();
        for (const auto& version : current.versions) {
            ui->versionSelectionBox->addItem(version);
        }
        dialog->setSuggestedPack();
    };

    current.versions.clear();

    QJsonParseError parse_error{};
    auto doc = QJsonDocument::fromJson(*response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        qWarning() << "Error while parsing JSON response from Solder at " << parse_error.offset << " reason: " << parse_error.errorString();
        qWarning() << *response;
        fallback();
        return;
    }
    auto obj = doc.object();

    TechnicSolder::Pack pack;
    try {
        TechnicSolder::loadPack(pack, obj);
    } catch (const JSONValidationError& err) {
        qCritical() << "Couldn't parse Solder pack metadata:" << err.cause();
        fallback();
        return;
    }

    current.versionsLoaded = true;
    current.recommended = pack.recommended;
    current.versions.append(pack.builds);

    ui->versionSelectionBox->clear();
    metadataLoaded();
}

void TechnicPage::onVersionSelectionChanged(QString version)
{
    if (version.isNull() || version.isEmpty()) {
        selectedVersion = "";
        return;
    }

    selectedVersion = version;
    selectVersion();
}
