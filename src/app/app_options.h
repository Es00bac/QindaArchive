// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// QML option maps -> core option structs.
#include "archive_service.h"
#include <QVariantMap>

// Keys: level, method, solid, threads, password, encryptHeaders,
// encryptionMethod, volumeSize (bytes) or volumeSizeMB, comment, storeSymlinks.
qa::CompressionOptions compressionFromMap(const QVariantMap &map);
// "ask", "overwrite", "skip", "rename", "newer"
qa::OverwritePolicy overwritePolicyFromString(const QString &value);
