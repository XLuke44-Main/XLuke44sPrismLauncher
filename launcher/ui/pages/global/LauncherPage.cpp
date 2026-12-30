// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (c) 2022 dada513 <dada513@protonmail.com>
 *  Copyright (C) 2022 Tayou <git@tayou.org>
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

#include "LauncherPage.h"
#include "ui_LauncherPage.h"

#include <QDir>
#include <QCoreApplication>
#include <QFileDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHash>
#include <QSet>
#include <QPoint>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QVBoxLayout>
#include <QTextCharFormat>
#include <utility>

#include <FileSystem.h>
#include "Application.h"
#include "DownloadDirectory.h"
#include "BuildConfig.h"
#include "InstanceList.h"
#include "Exception.h"
#include "meta/Index.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "minecraft/BulkVersionDownloadTask.h"
#include "minecraft/PackProfile.h"
#include "net/Mode.h"
#include "ui/dialogs/ProgressDialog.h"
#include "settings/SettingsObject.h"
#include "ui/pages/instance/VersionPage.h"
#include "ui/themes/ITheme.h"

#include <QApplication>
#include <QProcess>

enum InstSortMode {

    Sort_Name,

    Sort_LastLaunch
};

namespace {
struct LoaderDescriptor {
    QString uid;
    QString name;
};

const QList<LoaderDescriptor>& bulkDownloadLoaders()
{
    static const QList<LoaderDescriptor> loaders = {
        { "net.neoforged", QCoreApplication::translate("LauncherPage", "NeoForge") },
        { "net.minecraftforge", QCoreApplication::translate("LauncherPage", "Forge") },
        { "net.fabricmc.fabric-loader", QCoreApplication::translate("LauncherPage", "Fabric") },
        { "org.quiltmc.quilt-loader", QCoreApplication::translate("LauncherPage", "Quilt") },
        { "com.mumfrey.liteloader", QCoreApplication::translate("LauncherPage", "LiteLoader") }
    };
    return loaders;
}

bool loadMetadataEntity(Meta::BaseEntity* entity, QWidget* parent)
{
    entity->load(Net::Mode::Online);
    auto task = entity->getCurrentTask();
    if (task) {
        ProgressDialog dialog(parent);
        dialog.execWithTaskWithoutActivation(task.get());
    }
    return entity->isLoaded();
}

QString minecraftRequirement(const Meta::Version::Ptr& version)
{
    for (const auto& requirement : version->requiredSet()) {
        if (requirement.uid == "net.minecraft" && !requirement.equalsVersion.isEmpty())
            return requirement.equalsVersion;
    }
    return {};
}
}

LauncherPage::LauncherPage(QWidget* parent) : QWidget(parent), ui(new Ui::LauncherPage)
{
    ui->setupUi(this);
    auto origForeground = ui->fontPreview->palette().color(ui->fontPreview->foregroundRole());
    auto origBackground = ui->fontPreview->palette().color(ui->fontPreview->backgroundRole());
    m_colors.reset(new LogColorCache(origForeground, origBackground));

    ui->sortingModeGroup->setId(ui->sortByNameBtn, Sort_Name);
    ui->sortingModeGroup->setId(ui->sortLastLaunchedBtn, Sort_LastLaunch);

    defaultFormat = new QTextCharFormat(ui->fontPreview->currentCharFormat());

    m_languageModel = APPLICATION->translations();
    loadSettings();

    connect(ui->fontSizeBox, SIGNAL(valueChanged(int)), SLOT(refreshFontPreview()));
    connect(ui->consoleFont, SIGNAL(currentFontChanged(QFont)), SLOT(refreshFontPreview()));

}

LauncherPage::~LauncherPage()
{
    delete ui;
    delete defaultFormat;
}

bool LauncherPage::apply()
{
    applySettings();
    return true;
}

void LauncherPage::on_instDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(this, tr("Instance Folder"), ui->instDirTextBox->text());

    if (!raw_dir.isEmpty() && QDir(raw_dir).exists()) {
        QString cooked_dir = FS::NormalizePath(raw_dir);
        if (FS::checkProblemticPathJava(QDir(cooked_dir))) {
            QMessageBox warning;
            warning.setText(
                tr("You're trying to specify an instance folder which\'s path "
                   "contains at least one \'!\'. "
                   "Java is known to cause problems if that is the case, your "
                   "instances (probably) won't start!"));
            warning.setInformativeText(
                tr("Do you really want to use this path? "
                   "Selecting \"No\" will close this and not alter your instance path."));
            warning.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
            int result = warning.exec();
            if (result == QMessageBox::Ok) {
                ui->instDirTextBox->setText(cooked_dir);
            }
        } else {
            ui->instDirTextBox->setText(cooked_dir);
        }
    }
}

void LauncherPage::on_iconsDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(this, tr("Icons Folder"), ui->iconsDirTextBox->text());

    if (!raw_dir.isEmpty() && QDir(raw_dir).exists()) {
        QString cooked_dir = FS::NormalizePath(raw_dir);
        ui->iconsDirTextBox->setText(cooked_dir);
    }
}

void LauncherPage::on_modsDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(this, tr("Mods Folder"), ui->modsDirTextBox->text());

    if (!raw_dir.isEmpty() && QDir(raw_dir).exists()) {
        QString cooked_dir = FS::NormalizePath(raw_dir);
        ui->modsDirTextBox->setText(cooked_dir);
    }
}

void LauncherPage::on_downloadsDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(this, tr("Downloads Folder"), ui->downloadsDirTextBox->text());

    if (!raw_dir.isEmpty() && QDir(raw_dir).exists()) {
        QString cooked_dir = FS::NormalizePath(raw_dir);
        ui->downloadsDirTextBox->setText(cooked_dir);
    }
}

void LauncherPage::on_metadataDisableBtn_clicked()
{
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
}

void LauncherPage::on_downloadAllInstancesButton_clicked()
{
    auto instances = APPLICATION->instances();
    QList<InstancePtr> instancesToUpdate;
    instancesToUpdate.reserve(instances->count());
    for (int i = 0; i < instances->count(); ++i) {
        instancesToUpdate.append(instances->at(i));
    }

    for (const auto& instance : instancesToUpdate) {
        if (instance) {
            VersionPage::downloadAll(instance.get());
        }
    }
}

void LauncherPage::on_downloadAllVersionsButton_clicked()
{
    QMenu menu(this);
    QAction* minecraftAction = menu.addAction(tr("Minecraft"));
    QAction* releasesOnlyAction = menu.addAction(tr("Minecraft (Releases Only)"));
    menu.addSeparator();
    QHash<QAction*, LoaderDescriptor> loaderActions;
    for (const auto& loader : bulkDownloadLoaders()) {
        QAction* action = menu.addAction(loader.name);
        loaderActions.insert(action, loader);
    }

    QAction* chosenAction = menu.exec(ui->downloadAllVersionsButton->mapToGlobal(QPoint(0, ui->downloadAllVersionsButton->height())));
    if (!chosenAction)
        return;

    auto index = APPLICATION->metadataIndex();
    if (!loadMetadataEntity(index.get(), this)) {
        QMessageBox::warning(this, tr("Version metadata unavailable"), tr("The launcher could not load version metadata. No versions were queued."));
        return;
    }

    QList<BulkVersionDownloadTask::Download> downloads;
    if (chosenAction == minecraftAction || chosenAction == releasesOnlyAction) {
        auto minecraftVersions = index->get("net.minecraft");
        if (!minecraftVersions || !loadMetadataEntity(minecraftVersions.get(), this)) {
            QMessageBox::warning(this, tr("Version metadata unavailable"), tr("Minecraft version metadata could not be loaded."));
            return;
        }
        for (const auto& version : minecraftVersions->versions()) {
            
            
            
            if (chosenAction == releasesOnlyAction &&
                version->type().trimmed().compare(QStringLiteral("snapshot"), Qt::CaseInsensitive) == 0)
                continue;
            downloads.append({ version->version(), QString(), QString(), QString() });
        }
    } else {
        const auto loader = loaderActions.value(chosenAction);
        auto loaderVersions = index->get(loader.uid);
        if (!loaderVersions || !loadMetadataEntity(loaderVersions.get(), this)) {
            QMessageBox::warning(this, tr("Version metadata unavailable"), tr("%1 version metadata could not be loaded.").arg(loader.name));
            return;
        }

        auto minecraftVersions = index->get("net.minecraft");
        if (!minecraftVersions || !loadMetadataEntity(minecraftVersions.get(), this)) {
            QMessageBox::warning(this, tr("Version metadata unavailable"), tr("Minecraft version metadata could not be loaded."));
            return;
        }

        QStringList availableMinecraftVersions;
        for (const auto& version : minecraftVersions->versions())
            availableMinecraftVersions.append(version->version());

        QStringList compatibleMinecraftVersions;
        QSet<QString> seenMinecraftVersions;
        const auto availableLoaderVersions = loaderVersions->versions();
        for (const auto& version : availableLoaderVersions) {
            const QString requiredMinecraft = minecraftRequirement(version);
            if (requiredMinecraft.isEmpty()) {
                for (const auto& minecraftVersion : availableMinecraftVersions) {
                    if (!seenMinecraftVersions.contains(minecraftVersion)) {
                        seenMinecraftVersions.insert(minecraftVersion);
                        compatibleMinecraftVersions.append(minecraftVersion);
                    }
                }
            } else if (availableMinecraftVersions.contains(requiredMinecraft) && !seenMinecraftVersions.contains(requiredMinecraft)) {
                seenMinecraftVersions.insert(requiredMinecraft);
                compatibleMinecraftVersions.append(requiredMinecraft);
            }
        }
        if (compatibleMinecraftVersions.isEmpty()) {
            QMessageBox::information(this, tr("No compatible versions"), tr("No compatible Minecraft versions were found for %1.").arg(loader.name));
            return;
        }

        QDialog versionDialog(this);
        versionDialog.setWindowTitle(tr("Select Minecraft version"));
        auto* layout = new QVBoxLayout(&versionDialog);
        layout->addWidget(new QLabel(tr("Choose a Minecraft version for which to download every available %1 version.").arg(loader.name), &versionDialog));
        auto* versionList = new QListWidget(&versionDialog);
        versionList->addItem(tr("All"));
        versionList->item(0)->setData(Qt::UserRole, QStringLiteral("*"));
        for (const auto& minecraftVersion : compatibleMinecraftVersions) {
            auto* item = new QListWidgetItem(minecraftVersion, versionList);
            item->setData(Qt::UserRole, minecraftVersion);
        }
        versionList->setCurrentRow(0);
        layout->addWidget(versionList);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &versionDialog);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &versionDialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &versionDialog, &QDialog::reject);
        connect(versionList, &QListWidget::itemDoubleClicked, &versionDialog, &QDialog::accept);
        versionDialog.resize(420, 460);
        if (versionDialog.exec() != QDialog::Accepted || !versionList->currentItem())
            return;

        const QString selectedMinecraft = versionList->currentItem()->data(Qt::UserRole).toString();
        for (const auto& version : availableLoaderVersions) {
            const QString requiredMinecraft = minecraftRequirement(version);
            if (selectedMinecraft == "*") {
                if (requiredMinecraft.isEmpty()) {
                    for (const auto& minecraftVersion : compatibleMinecraftVersions)
                        downloads.append({ minecraftVersion, loader.uid, loader.name, version->version() });
                } else if (compatibleMinecraftVersions.contains(requiredMinecraft)) {
                    downloads.append({ requiredMinecraft, loader.uid, loader.name, version->version() });
                }
            } else if (requiredMinecraft.isEmpty() || requiredMinecraft == selectedMinecraft) {
                downloads.append({ selectedMinecraft, loader.uid, loader.name, version->version() });
            }
        }
    }

    if (downloads.isEmpty()) {
        QMessageBox::information(this, tr("No versions available"), tr("There are no versions available to download for the selected option."));
        return;
    }

    const auto response = QMessageBox::warning(this, tr("Large download"),
                                               tr("Downloading %1 versions may use a large amount of storage space. Do you want to continue?").arg(downloads.size()),
                                               QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (response != QMessageBox::Yes)
        return;

    auto task = makeShared<BulkVersionDownloadTask>(std::move(downloads));
    ProgressDialog progress(this);
    progress.setSkipButton(true, tr("Cancel"));
    progress.execWithTask(task.get());
    if (task->getState() == Task::State::Failed) {
        QMessageBox::warning(this, tr("Version download incomplete"), task->failReason());
    }
}

void LauncherPage::applySettings()
{
    auto s = APPLICATION->settings();

    s->set("MenuBarInsteadOfToolBar", ui->preferMenuBarCheckBox->isChecked());

    s->set("NumberOfConcurrentTasks", ui->numberOfConcurrentTasksSpinBox->value());
    s->set("NumberOfConcurrentDownloads", ui->numberOfConcurrentDownloadsSpinBox->value());
    s->set("DisableValidation", ui->disableValidationCheckBox->isChecked());

    s->set("ShowConsole", ui->showConsoleCheck->isChecked());
    s->set("AutoCloseConsole", ui->autoCloseConsoleCheck->isChecked());
    s->set("ShowConsoleOnError", ui->showConsoleErrorCheck->isChecked());
    QString consoleFontFamily = ui->consoleFont->currentFont().family();
    s->set("ConsoleFont", consoleFontFamily);
    s->set("ConsoleFontSize", ui->fontSizeBox->value());
    s->set("ConsoleMaxLines", ui->lineLimitSpinBox->value());
    s->set("ConsoleOverflowStop", ui->checkStopLogging->checkState() != Qt::Unchecked);

    s->set("InstanceDir", ui->instDirTextBox->text());
    s->set("CentralModsDir", ui->modsDirTextBox->text());
    s->set("IconsDir", ui->iconsDirTextBox->text());
    QString downloadsDir = ui->downloadsDirTextBox->text();
    if (!DownloadDirectory::isUsable(downloadsDir, true)) {
        QString error;
        QString fallback = DownloadDirectory::resolve(&error);
        QMessageBox::warning(this, tr("Invalid Downloads directory"),
                             tr("The selected Downloads directory must be writable and must not be the home directory.\n%1")
                                 .arg(error));
        if (fallback.isEmpty())
            downloadsDir = s->get("DownloadsDir").toString();
        else
            downloadsDir = fallback;
        ui->downloadsDirTextBox->setText(downloadsDir);
    }
    if (DownloadDirectory::isUsable(downloadsDir, false))
        s->set("DownloadsDir", downloadsDir);
    s->set("DownloadsDirWatchRecursive", ui->downloadsDirWatchRecursiveCheckBox->isChecked());

    auto sortMode = (InstSortMode)ui->sortingModeGroup->checkedId();
    switch (sortMode) {
        case Sort_LastLaunch:
            s->set("InstSortMode", "LastLaunch");
            break;
        case Sort_Name:
        default:
            s->set("InstSortMode", "Name");
            break;
    }

    s->set("ModMetadataDisabled", ui->metadataDisableBtn->isChecked());
    s->set("ModDependenciesDisabled", ui->dependenciesDisableBtn->isChecked());
    s->set("EnableGroupReordering", ui->enableGroupReorderingCheckBox->isChecked());
}
void LauncherPage::loadSettings()
{
    auto s = APPLICATION->settings();

    ui->toolsBox->setEnabled(!QMenuBar().isNativeMenuBar());
    ui->preferMenuBarCheckBox->setChecked(s->get("MenuBarInsteadOfToolBar").toBool());

    ui->numberOfConcurrentTasksSpinBox->setValue(s->get("NumberOfConcurrentTasks").toInt());
    ui->numberOfConcurrentDownloadsSpinBox->setValue(s->get("NumberOfConcurrentDownloads").toInt());
    ui->disableValidationCheckBox->setChecked(s->get("DisableValidation").toBool());

    ui->showConsoleCheck->setChecked(s->get("ShowConsole").toBool());
    ui->autoCloseConsoleCheck->setChecked(s->get("AutoCloseConsole").toBool());
    ui->showConsoleErrorCheck->setChecked(s->get("ShowConsoleOnError").toBool());
    QString fontFamily = APPLICATION->settings()->get("ConsoleFont").toString();
    QFont consoleFont(fontFamily);
    ui->consoleFont->setCurrentFont(consoleFont);

    bool conversionOk = true;
    int fontSize = APPLICATION->settings()->get("ConsoleFontSize").toInt(&conversionOk);
    if (!conversionOk) {
        fontSize = 11;
    }
    ui->fontSizeBox->setValue(fontSize);
    refreshFontPreview();
    ui->lineLimitSpinBox->setValue(s->get("ConsoleMaxLines").toInt());
    ui->checkStopLogging->setChecked(s->get("ConsoleOverflowStop").toBool());

    ui->instDirTextBox->setText(s->get("InstanceDir").toString());
    ui->modsDirTextBox->setText(s->get("CentralModsDir").toString());
    ui->iconsDirTextBox->setText(s->get("IconsDir").toString());
    ui->downloadsDirTextBox->setText(s->get("DownloadsDir").toString());
    ui->downloadsDirWatchRecursiveCheckBox->setChecked(s->get("DownloadsDirWatchRecursive").toBool());

    QString sortMode = s->get("InstSortMode").toString();

    if (sortMode == "LastLaunch") {
        ui->sortLastLaunchedBtn->setChecked(true);
    } else {
        ui->sortByNameBtn->setChecked(true);
    }

    ui->metadataDisableBtn->setChecked(s->get("ModMetadataDisabled").toBool());
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
    ui->dependenciesDisableBtn->setChecked(s->get("ModDependenciesDisabled").toBool());
    ui->enableGroupReorderingCheckBox->setChecked(s->get("EnableGroupReordering").toBool());
}

void LauncherPage::refreshFontPreview()
{
    int fontSize = ui->fontSizeBox->value();
    QString fontFamily = ui->consoleFont->currentFont().family();
    ui->fontPreview->clear();
    defaultFormat->setFont(QFont(fontFamily, fontSize));
    {
        QTextCharFormat format(*defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Error));

        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Something/ERROR] A spooky error!"), format);
        workCursor.insertBlock();
    }
    {
        QTextCharFormat format(*defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Message));

        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Test/INFO] A harmless message..."), format);
        workCursor.insertBlock();
    }
    {
        QTextCharFormat format(*defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Warning));

        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Something/WARN] A not so spooky warning."), format);
        workCursor.insertBlock();
    }
}

void LauncherPage::retranslate()
{
    ui->retranslateUi(this);
}
