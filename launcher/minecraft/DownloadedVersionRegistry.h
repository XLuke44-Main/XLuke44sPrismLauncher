#pragma once

#include <QSet>
#include <QString>

class PackProfile;



class DownloadedVersionRegistry {
   public:
    static QString identity(const QString& minecraftVersion, const QString& uid, const QString& version);
    static bool record(PackProfile* profile, QString* error = nullptr);
    static QSet<QString> availableIdentities();
};
