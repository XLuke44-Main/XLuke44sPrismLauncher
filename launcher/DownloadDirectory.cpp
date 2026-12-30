#include "DownloadDirectory.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QDebug>
#include <QObject>
#include <QStringList>

#ifdef Q_OS_LINUX
#include <QFile>
#endif

namespace {
QString normalizedPath(const QString& path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed()));
}

bool samePath(const QString& left, const QString& right)
{
    QFileInfo a(left), b(right);
    QString ap = a.canonicalFilePath();
    QString bp = b.canonicalFilePath();
    if (ap.isEmpty()) ap = a.absoluteFilePath();
    if (bp.isEmpty()) bp = b.absoluteFilePath();
#ifdef Q_OS_WIN
    return ap.compare(bp, Qt::CaseInsensitive) == 0;
#else
    return ap == bp;
#endif
}

bool writableDirectory(const QString& path, bool createIfMissing)
{
    if (path.trimmed().isEmpty())
        return false;
    const QString normalized = normalizedPath(path);
    QFileInfo info(normalized);
    if (!info.exists()) {
        if (!createIfMissing || !QDir().mkpath(normalized))
            return false;
        info.setFile(normalized);
    }
    if (!info.exists() || !info.isDir() || !info.isWritable())
        return false;
    QTemporaryFile probe(QDir(normalized).filePath(".xluke-download-test-XXXXXX"));
    if (!probe.open())
        return false;
    probe.close();
    probe.remove();
    return true;
}

#ifdef Q_OS_LINUX
QString xdgDownloadsDirectory()
{
    const QString home = QDir::homePath();
    QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (configHome.isEmpty() || !QDir::isAbsolutePath(configHome))
        configHome = QDir(home).filePath(".config");
    const QString configFile = QDir(configHome).filePath("user-dirs.dirs");
    QFile file(configFile);
    if (!file.open(QFile::ReadOnly | QFile::Text))
        return {};

    static const QRegularExpression expression(QStringLiteral("^\\s*XDG_DOWNLOAD_DIR\\s*=\\s*\"([^\"]*)\"\\s*(?:#.*)?$"));
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        const auto match = expression.match(line);
        if (!match.hasMatch())
            continue;
        QString value = match.captured(1);


        if (value.contains("$(") || value.contains('`'))
            return {};
        value.replace("\\\"", "\"");
        value.replace("\\\\", "\\");
        value.replace("${HOME}", home);
        value.replace("$HOME", home);
        if (value.contains('$') || !QDir::isAbsolutePath(value))
            return {};
        const QString result = normalizedPath(value);
        if (DownloadDirectory::isHomeDirectory(result))
            return {};
        return result;
    }
    return {};
}
#endif
}

namespace DownloadDirectory {
bool isHomeDirectory(const QString& path)
{
    const QString home = QDir::homePath();
    return !home.isEmpty() && samePath(path, home);
}

bool isUsable(const QString& path, bool createIfMissing)
{
    return !isHomeDirectory(path) && writableDirectory(path, createIfMissing);
}

QString resolve(QString* error)
{
    QStringList candidates;
#ifdef Q_OS_LINUX
    const QString xdg = xdgDownloadsDirectory();
    if (!xdg.isEmpty())
        candidates.append(xdg);
#endif
    const QString qtDownloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (!qtDownloads.isEmpty() && !isHomeDirectory(qtDownloads))
        candidates.append(qtDownloads);

    const QString home = QDir::homePath();
    const QString existingDownloads = QDir(home).filePath("Downloads");
    const QString existingLocalized = QDir(home).filePath("Pobrane");
    if (QFileInfo(existingDownloads).isDir())
        candidates.append(existingDownloads);
    if (QFileInfo(existingLocalized).isDir())
        candidates.append(existingLocalized);


    candidates.append(existingDownloads);

    for (const QString& candidate : candidates) {
        if (isUsable(candidate, true))
            return QFileInfo(candidate).absoluteFilePath();
    }

    const QString temporaryFallback = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                          .filePath("XLuke44sPrismLauncher-Downloads");
    if (!temporaryFallback.isEmpty() && isUsable(temporaryFallback, true)) {
        qWarning() << "Could not use a home Downloads directory; using a private temporary download directory:" << temporaryFallback;
        return QFileInfo(temporaryFallback).absoluteFilePath();
    }
    if (error)
        *error = QObject::tr("No writable Downloads directory is available. Select a writable directory in launcher settings.");
    return {};
}
}
