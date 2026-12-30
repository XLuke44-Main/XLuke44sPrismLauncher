#include "ModpackInfoCache.h"

#include "Application.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace {

QString cacheDirectory(const QString& provider)
{
    return QDir(APPLICATION->dataRoot()).filePath(QStringLiteral("modpack-info/%1").arg(provider));
}

QString cacheFilePath(const QString& provider, const QString& id)
{
    const auto key = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(cacheDirectory(provider)).filePath(QString::fromLatin1(key) + QStringLiteral(".json"));
}

bool isComplete(const QString& provider, const QString& id, const QJsonObject& data)
{
    return !provider.isEmpty() && !id.isEmpty() && data.value(QStringLiteral("name")).isString() &&
           !data.value(QStringLiteral("name")).toString().trimmed().isEmpty() && data.value(QStringLiteral("detailsHtml")).isString() &&
           !data.value(QStringLiteral("detailsHtml")).toString().trimmed().isEmpty();
}

bool writeRecord(const QString& provider, const QString& id, QJsonObject record)
{
    QDir directory(cacheDirectory(provider));
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        return false;
    }

    record.insert(QStringLiteral("provider"), provider);
    record.insert(QStringLiteral("id"), id);
    record.insert(QStringLiteral("cacheVersion"), 1);

    QSaveFile file(cacheFilePath(provider, id));
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

}

namespace ModpackInfoCache {

bool saveDownloaded(const QString& provider, const QString& id, const QJsonObject& data)
{
    if (!isComplete(provider, id, data)) {
        return false;
    }
    if (hasDownloaded(provider, id)) {
        return refreshDownloaded(provider, id, data);
    }
    return writeRecord(provider, id, data);
}

bool refreshDownloaded(const QString& provider, const QString& id, const QJsonObject& data)
{
    if (!hasDownloaded(provider, id) || !isComplete(provider, id, data)) {
        return false;
    }
    auto record = load(provider, id);
    for (auto iter = data.constBegin(); iter != data.constEnd(); ++iter) {
        if (iter.value().isNull()) {
            continue;
        }
        if (iter.value().isString() && iter.value().toString().trimmed().isEmpty()) {
            continue;
        }
        if (iter.value().isArray() && iter.value().toArray().isEmpty() && record.value(iter.key()).isArray() &&
            !record.value(iter.key()).toArray().isEmpty()) {
            continue;
        }
        if (iter.value().isObject()) {
            auto incomingObject = iter.value().toObject();
            auto existingObject = record.value(iter.key()).toObject();
            for (auto field = incomingObject.constBegin(); field != incomingObject.constEnd(); ++field) {
                if (field.value().isNull() || (field.value().isString() && field.value().toString().trimmed().isEmpty())) {
                    continue;
                }
                if (field.value().isArray() && field.value().toArray().isEmpty() && existingObject.value(field.key()).isArray() &&
                    !existingObject.value(field.key()).toArray().isEmpty()) {
                    continue;
                }
                if (field.value().isBool() && !field.value().toBool() && existingObject.value(field.key()).toBool()) {
                    continue;
                }
                existingObject.insert(field.key(), field.value());
            }
            if (!existingObject.isEmpty()) {
                record.insert(iter.key(), existingObject);
            }
            continue;
        }
        if (iter.value().isBool() && !iter.value().toBool() && record.value(iter.key()).toBool()) {
            continue;
        }
        record.insert(iter.key(), iter.value());
    }
    return writeRecord(provider, id, record);
}

QJsonObject load(const QString& provider, const QString& id)
{
    QFile file(cacheFilePath(provider, id));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return {};
    }
    const auto record = document.object();
    if (record.value(QStringLiteral("provider")).toString() != provider || record.value(QStringLiteral("id")).toString() != id ||
        !isComplete(provider, id, record)) {
        return {};
    }
    return record;
}

QList<QJsonObject> loadAll(const QString& provider)
{
    QList<QJsonObject> records;
    QDir directory(cacheDirectory(provider));
    const auto files = directory.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);
    for (const auto& fileName : files) {
        QFile file(directory.filePath(fileName));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        QJsonParseError error{};
        const auto document = QJsonDocument::fromJson(file.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            continue;
        }
        const auto record = document.object();
        const auto id = record.value(QStringLiteral("id")).toString();
        if (record.value(QStringLiteral("provider")).toString() == provider && isComplete(provider, id, record)) {
            records.append(record);
        }
    }
    return records;
}

bool hasDownloaded(const QString& provider, const QString& id)
{
    return !load(provider, id).isEmpty();
}

}
