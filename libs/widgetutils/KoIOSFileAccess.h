/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KOIOSFILEACCESS_H
#define KOIOSFILEACCESS_H

#include <QString>
#include <QStringList>
#include <kritawidgetutils_export.h>

namespace KoIOSFileAccess {

/**
 * On iOS/iPadOS, files selected through UIDocumentPickerViewController or opened from
 * the Files app often live in File Provider Storage (e.g. Downloads, iCloud Drive)
 * behind a security-scoped URL. Once QFileDialog returns a plain QString path, the
 * app sandbox cannot open or stat the path directly unless security-scoped access is
 * acquired and the file is staged into Krita's local cache directory.
 *
 * Returns a readable sandbox-local copy preserving the original filename and extension,
 * or the original path if it is already directly readable inside the sandbox.
 */
KRITAWIDGETUTILS_EXPORT QString stageSecurityScopedFileForRead(const QString &inputPath);
KRITAWIDGETUTILS_EXPORT QStringList stageSecurityScopedFilesForRead(const QStringList &inputPaths);

} // namespace KoIOSFileAccess

#endif // KOIOSFILEACCESS_H
