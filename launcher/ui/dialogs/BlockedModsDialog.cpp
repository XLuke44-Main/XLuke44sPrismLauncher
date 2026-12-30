
// SPDX-License-Identifier: GPL-3.0-only

/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 Rachel Powers <508861+Ryex@users.noreply.github.com>
 *  Copyright (C) 2022 kumquat-ir <66188216+kumquat-ir@users.noreply.github.com>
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
 */

#include "BlockedModsDialog.h"
#include "ui_BlockedModsDialog.h"

#include "Application.h"
#include "DownloadDirectory.h"
#include "modplatform/helpers/HashUtils.h"

#include <QDebug>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QMimeData>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>

BlockedModsDialog::BlockedModsDialog(QWidget* parent, const QString& title, const QString& text, QList<BlockedMod>& mods, QString hash_type)
    : QDialog(parent), ui(new Ui::BlockedModsDialog), m_mods(mods), m_hash_type(hash_type)
{
    m_hashing_task = shared_qobject_ptr<ConcurrentTask>(
        new ConcurrentTask(this, "MakeHashesTask", APPLICATION->settings()->get("NumberOfConcurrentTasks").toInt()));
    connect(m_hashing_task.get(), &Task::finished, this, &BlockedModsDialog::hashTaskFinished);

    ui->setupUi(this);

    m_openMissingButton = ui->buttonBox->addButton(tr("Open Missing"), QDialogButtonBox::ActionRole);
    connect(m_openMissingButton, &QPushButton::clicked, this, [this]() { openAll(true); });

    auto downloadFolderButton = ui->buttonBox->addButton(tr("Add Download Folder"), QDialogButtonBox::ActionRole);
    connect(downloadFolderButton, &QPushButton::clicked, this, &BlockedModsDialog::addDownloadFolder);

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &BlockedModsDialog::directoryChanged);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &BlockedModsDialog::fileChanged);
    m_fallbackScanTimer.setInterval(30000);
    connect(&m_fallbackScanTimer, &QTimer::timeout, this, [this] {
        refreshWatcherState();
        for (const auto& root : m_fallbackRoots)
            scanPath(root, false, m_recursiveRoots.contains(root));
        runHashTask();
    });

    qDebug() << "[Blocked Mods Dialog] Mods List: " << mods;

     
    QTimer::singleShot(0, this, [this] {
        setupWatch();
        scanPaths();
        update();
    });

    this->setWindowTitle(title);
    ui->labelDescription->setText(text);

    connect(ui->textBrowserWatched, &QTextBrowser::anchorClicked, this, [](const QUrl url) { QDesktopServices::openUrl(url); });

    setAcceptDrops(true);

    update();
}

BlockedModsDialog::~BlockedModsDialog()
{
    delete ui;
}

void BlockedModsDialog::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls()) {
        e->acceptProposedAction();
    }
}

void BlockedModsDialog::dropEvent(QDropEvent* e)
{
    for (QUrl& url : e->mimeData()->urls()) {
        if (url.scheme().isEmpty()) {   
            url.setScheme("file");
        }

        if (!url.isLocalFile()) {   
            continue;
        }

        QString filePath = url.toLocalFile();
        qDebug() << "[Blocked Mods Dialog] Dropped file:" << filePath;
        addHashTask(filePath);

        QFileInfo file = QFileInfo(filePath);
        QString path = file.dir().absolutePath();
        qDebug() << "[Blocked Mods Dialog] Adding watch path:" << path;
        watchPath(path, false);
    }
    scanPaths();
    update();
}

void BlockedModsDialog::done(int r)
{
    QDialog::done(r);
    m_fallbackScanTimer.stop();
    disconnect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &BlockedModsDialog::directoryChanged);
    disconnect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &BlockedModsDialog::fileChanged);
}

void BlockedModsDialog::openAll(bool missingOnly)
{
    for (auto& mod : m_mods) {
        if (!missingOnly || !mod.matched) {
            QDesktopServices::openUrl(mod.websiteUrl);
        }
    }
}

void BlockedModsDialog::addDownloadFolder()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Select directory where you downloaded the mods"),
                                                    APPLICATION->settings()->get("DownloadsDir").toString(), QFileDialog::ShowDirsOnly);
    if (dir.isEmpty())
        return;
    qDebug() << "[Blocked Mods Dialog] Adding watch path:" << dir;
    QString canonical = QFileInfo(dir).canonicalFilePath();
    if (canonical.isEmpty()) canonical = QFileInfo(dir).absoluteFilePath();
    m_recursiveRoots.insert(QDir::cleanPath(canonical));
    watchPath(dir, true);
    scanPath(dir, true, true);
    update();
}

void BlockedModsDialog::update()
{
    QString text;
    QString span;

    for (auto& mod : m_mods) {
        if (mod.matched) {

            span = QString(tr("<span style=\"color:green\"> &#x2714; Found at %1 </span>")).arg(mod.localPath);
        } else {

            span = QString(tr("<span style=\"color:red\"> &#x2718; Not Found </span>"));
        }
        text += QString(tr("%1: <a href='%2'>%2</a> <p>Hash: %3 %4</p> <br/>")).arg(mod.name, mod.websiteUrl, mod.hash, span);
    }

    ui->textBrowserModsListing->setText(text);

    QString watching;
    for (auto& dir : m_watcher.directories()) {
        QUrl fileURL = QUrl::fromLocalFile(dir);
        watching += QString("<a href=\"%1\">%2</a><br/>").arg(fileURL.toString(), dir);
    }

    ui->textBrowserWatched->setText(watching);

    if (allModsMatched()) {
        ui->labelModsFound->setText("<span style=\"color:green\">✔</span>" + tr("All mods found"));
        m_openMissingButton->setDisabled(true);
    } else {
        ui->labelModsFound->setText(tr("Please download the missing mods."));
        m_openMissingButton->setDisabled(false);
    }
}

void BlockedModsDialog::directoryChanged(QString path)
{
    qDebug() << "[Blocked Mods Dialog] Directory changed: " << path;
    refreshWatcherState();
    QFileInfo changed(path);
    QString canonical = changed.canonicalFilePath();
    if (canonical.isEmpty()) canonical = changed.absoluteFilePath();
    canonical = QDir::cleanPath(canonical);
    const bool recursive = std::any_of(m_recursiveRoots.cbegin(), m_recursiveRoots.cend(), [&](const QString& root) {
        return canonical == root || canonical.startsWith(root + QDir::separator());
    });
    if (changed.exists() && changed.isDir())
        watchPath(path, recursive);
    validateMatchedMods();
    scanPath(path, true, recursive);
}

void BlockedModsDialog::fileChanged(QString path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath().isEmpty()
                                  ? QFileInfo(path).absoluteFilePath()
                                  : QFileInfo(path).canonicalFilePath();
    qDebug() << "[Blocked Mods Dialog] Watched file changed:" << canonical;
    for (auto& mod : m_mods) {
        if (mod.matched && QFileInfo(mod.localPath).absoluteFilePath() == QFileInfo(canonical).absoluteFilePath()) {
            mod.matched = false;
            mod.localPath.clear();
        }
    }
    QFileInfo info(canonical);
    if (info.exists() && info.isFile()) {
        watchFile(canonical);
        if (checkValidPath(canonical))
            addHashTask(canonical);
    }
    update();
    runHashTask();
}

void BlockedModsDialog::refreshWatcherState()
{
    const QStringList activePaths = m_watcher.directories();
    const QSet<QString> active(activePaths.cbegin(), activePaths.cend());
    for (auto it = m_watchedDirectories.begin(); it != m_watchedDirectories.end();) {
        if (!active.contains(*it) || !QFileInfo(*it).isDir())
            it = m_watchedDirectories.erase(it);
        else
            ++it;
    }
}

void BlockedModsDialog::setupWatch()
{
    const QString downloadsFolder = APPLICATION->settings()->get("DownloadsDir").toString();
    const QString modsFolder = APPLICATION->settings()->get("CentralModsDir").toString();
    const bool downloadsFolderWatchRecursive = APPLICATION->settings()->get("DownloadsDirWatchRecursive").toBool();
    if (DownloadDirectory::isHomeDirectory(downloadsFolder)) {
        qWarning() << "[Blocked Mods Dialog] Refusing to recursively watch the user's home directory as Downloads:" << downloadsFolder;
    } else if (!downloadsFolder.isEmpty()) {
        if (downloadsFolderWatchRecursive) {
            QString canonical = QFileInfo(downloadsFolder).canonicalFilePath();
            if (canonical.isEmpty()) canonical = QFileInfo(downloadsFolder).absoluteFilePath();
            m_recursiveRoots.insert(QDir::cleanPath(canonical));
        }
        watchPath(downloadsFolder, downloadsFolderWatchRecursive);
    }
    if (!modsFolder.isEmpty()) {
        QString canonical = QFileInfo(modsFolder).canonicalFilePath();
        if (canonical.isEmpty()) canonical = QFileInfo(modsFolder).absoluteFilePath();
        m_recursiveRoots.insert(QDir::cleanPath(canonical));
        watchPath(modsFolder, true);
    }
    if (!m_fallbackRoots.isEmpty())
        m_fallbackScanTimer.start();
}

void BlockedModsDialog::watchPath(QString path, bool watch_recursive)
{
    QFileInfo info(path);
    if (!info.exists() || !info.isDir() || !info.isReadable()) {
        qWarning() << "[Blocked Mods Dialog] Cannot watch missing, non-directory, or unreadable path:" << path;
        return;
    }
    QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty())
        canonical = info.absoluteFilePath();
    canonical = QDir::cleanPath(canonical);

    refreshWatcherState();
    if (!m_watchedDirectories.contains(canonical) && !m_watcher.directories().contains(canonical)) {
        qDebug() << "[Blocked Mods Dialog] Adding Watch Path:" << canonical;
        if (m_watcher.addPath(canonical)) {
            m_watchedDirectories.insert(canonical);
        } else {
            qWarning() << "[Blocked Mods Dialog] QFileSystemWatcher could not register directory; enabling periodic recursive scanning:" << canonical;
            QString fallbackRoot = canonical;
            for (const auto& root : m_recursiveRoots) {
                const QString cleanRoot = QDir::cleanPath(root);
                if (canonical == cleanRoot || canonical.startsWith(cleanRoot + QDir::separator())) {
                    fallbackRoot = cleanRoot;
                    break;
                }
            }
            m_fallbackRoots.insert(fallbackRoot);
            if (!m_fallbackScanTimer.isActive())
                m_fallbackScanTimer.start();
        }
    }

    if (!watch_recursive)
        return;
    QDirIterator iterator(canonical, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::NoIteratorFlags);
    while (iterator.hasNext())
        watchPath(iterator.next(), true);
}

void BlockedModsDialog::watchFile(const QString& path)
{
    QFileInfo info(path);
    if (!info.exists() || !info.isFile() || !info.isReadable())
        return;
    QString canonical = info.canonicalFilePath();
    if (canonical.isEmpty()) canonical = info.absoluteFilePath();
    if (m_watcher.files().contains(canonical))
        return;
    if (!m_watcher.addPath(canonical)) {
        qWarning() << "[Blocked Mods Dialog] QFileSystemWatcher could not register file; its parent directory will be rescanned:" << canonical;
        QString fallbackRoot = info.absolutePath();
        for (const auto& root : m_recursiveRoots) {
            const QString cleanRoot = QDir::cleanPath(root);
            if (fallbackRoot == cleanRoot || fallbackRoot.startsWith(cleanRoot + QDir::separator())) {
                fallbackRoot = cleanRoot;
                break;
            }
        }
        m_fallbackRoots.insert(fallbackRoot);
        if (!m_fallbackScanTimer.isActive())
            m_fallbackScanTimer.start();
    }
}
void BlockedModsDialog::scanPaths()
{
    refreshWatcherState();
    for (const auto& dir : m_watcher.directories())
        scanPath(dir, false);
    for (const auto& root : m_fallbackRoots)
        scanPath(root, false, true);
    runHashTask();
}

void BlockedModsDialog::scanPath(QString path, bool start_task, bool recursive)
{
    const QFileInfo rootInfo(path);
    if (!rootInfo.exists() || !rootInfo.isDir() || !rootInfo.isReadable())
        return;
    const auto flags = QDir::Files | QDir::Hidden | QDir::NoSymLinks;
    QDirIterator::IteratorFlags iteratorFlags = recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags;
    QDirIterator iterator(path, flags, iteratorFlags);
    while (iterator.hasNext()) {
        const QString file = iterator.next();
        if (!checkValidPath(file))
            continue;
        watchFile(file);
        addHashTask(file);
    }
    if (start_task)
        runHashTask();
}

void BlockedModsDialog::addHashTask(QString path)
{
    qDebug() << "[Blocked Mods Dialog] adding a Hash task for" << path << "to the pending set.";
    m_pending_hash_paths.insert(path);
}

void BlockedModsDialog::buildHashTask(QString path)
{
    auto hash_task = Hashing::createBlockedModHasher(path, ModPlatform::ResourceProvider::FLAME, m_hash_type);

    qDebug() << "[Blocked Mods Dialog] Creating Hash task for path: " << path;

    connect(hash_task.get(), &Task::succeeded, this, [this, hash_task, path] { checkMatchHash(hash_task->getResult(), path); });
    connect(hash_task.get(), &Task::failed, this, [path] { qDebug() << "Failed to hash path: " << path; });

    m_hashing_task->addTask(hash_task);
}

void BlockedModsDialog::checkMatchHash(QString hash, QString path)
{
    bool changed = false;
    bool alreadyMatchedAtPath = false;
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (auto& mod : m_mods) {
        if (!mod.matched || QFileInfo(mod.localPath).absoluteFilePath() != absolute)
            continue;
        if (mod.hash.compare(hash, Qt::CaseInsensitive) == 0) {
            alreadyMatchedAtPath = true;
        } else {
            qDebug() << "[Blocked Mods Dialog] Contents changed for previously matched file:" << path;
            mod.matched = false;
            mod.localPath.clear();
            changed = true;
        }
    }
    if (!alreadyMatchedAtPath) {
        for (auto& mod : m_mods) {
            if (mod.matched)
                continue;
            if (mod.hash.compare(hash, Qt::CaseInsensitive) == 0) {
                mod.matched = true;
                mod.localPath = absolute;
                changed = true;
                qDebug() << "[Blocked Mods Dialog] Hash match found:" << mod.name << hash << "| From path:" << path;
                break;
            }
        }
    }
    if (changed)
        update();
}

bool BlockedModsDialog::checkValidPath(QString path)
{
    const QFileInfo file = QFileInfo(path);
    const QString filename = file.fileName();

    auto compare = [](QString fsFilename, QString metadataFilename) {
        return metadataFilename.compare(fsFilename, Qt::CaseInsensitive) == 0;
    };

    auto laxCompare = [](QString fsfilename, QString metadataFilename) {

        QList<QChar> allowedSeperators = { '-', '+', '.', '_' };

        auto fsName = fsfilename.toLower();
        auto metaName = metadataFilename.toLower();

        for (auto sep : allowedSeperators) {
            fsName = fsName.replace(sep, ' ');
            metaName = metaName.replace(sep, ' ');
        }

        fsName = fsName.simplified();
        metaName = metaName.simplified();

        return fsName.compare(metaName) == 0;
    };

    for (auto& mod : m_mods) {
        if (compare(filename, mod.name)) {

            if (!mod.matched && mod.hash.isEmpty()) {
                mod.matched = true;
                mod.localPath = path;
                return false;
            }
            qDebug() << "[Blocked Mods Dialog] Name match found:" << mod.name << "| From path:" << path;
            return true;
        }
        if (laxCompare(filename, mod.name)) {
            qDebug() << "[Blocked Mods Dialog] Lax name match found:" << mod.name << "| From path:" << path;
            return true;
        }
    }

    return false;
}

bool BlockedModsDialog::allModsMatched()
{
    return std::all_of(m_mods.begin(), m_mods.end(), [](auto const& mod) { return mod.matched; });
}

void BlockedModsDialog::validateMatchedMods()
{
    bool changed = false;
    for (auto& mod : m_mods) {
        if (mod.matched) {
            QFileInfo file = QFileInfo(mod.localPath);
            if (!file.exists() || !file.isFile()) {
                qDebug() << "[Blocked Mods Dialog] File" << mod.localPath << "for mod" << mod.name
                         << "has vanished; marking it as not matched.";
                mod.localPath.clear();
                mod.matched = false;
                changed = true;
            } else {


                addHashTask(mod.localPath);
            }
        }
    }
    if (changed) {
        update();
    }
    if (!m_pending_hash_paths.isEmpty())
        runHashTask();
}

void BlockedModsDialog::runHashTask()
{
    if (!m_hashing_task->isRunning()) {
        m_rehash_pending = false;

        if (!m_pending_hash_paths.isEmpty()) {
            qDebug() << "[Blocked Mods Dialog] there are pending hash tasks, building and running tasks";

            auto path = m_pending_hash_paths.begin();
            while (path != m_pending_hash_paths.end()) {
                buildHashTask(*path);
                path = m_pending_hash_paths.erase(path);
            }

            m_hashing_task->start();
        }
    } else {
        qDebug() << "[Blocked Mods Dialog] queueing another run of the hashing task";
        qDebug() << "[Blocked Mods Dialog] pending hash tasks:" << m_pending_hash_paths;
        m_rehash_pending = true;
    }
}

void BlockedModsDialog::hashTaskFinished()
{
    qDebug() << "[Blocked Mods Dialog] All hash tasks finished";
    if (m_rehash_pending) {
        qDebug() << "[Blocked Mods Dialog] task finished with a rehash pending, rerunning";
        runHashTask();
    }
}

QDebug operator<<(QDebug debug, const BlockedMod& m)
{
    QDebugStateSaver saver(debug);

    debug.nospace() << "{ name: " << m.name << ", websiteUrl: " << m.websiteUrl << ", hash: " << m.hash << ", matched: " << m.matched
                    << ", localPath: " << m.localPath << "}";

    return debug;
}
