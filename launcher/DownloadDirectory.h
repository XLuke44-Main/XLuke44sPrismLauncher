#pragma once

#include <QString>

namespace DownloadDirectory {


QString resolve(QString* error = nullptr);
bool isUsable(const QString& path, bool createIfMissing = false);
bool isHomeDirectory(const QString& path);
}
