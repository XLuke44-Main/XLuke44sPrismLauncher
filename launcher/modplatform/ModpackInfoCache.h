#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

namespace ModpackInfoCache {

bool saveDownloaded(const QString& provider, const QString& id, const QJsonObject& data);
bool refreshDownloaded(const QString& provider, const QString& id, const QJsonObject& data);
QJsonObject load(const QString& provider, const QString& id);
QList<QJsonObject> loadAll(const QString& provider);
bool hasDownloaded(const QString& provider, const QString& id);

}
