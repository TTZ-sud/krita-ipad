/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "KoIOSFileAccess.h"

#import <Foundation/Foundation.h>

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

namespace KoIOSFileAccess {

QString stageSecurityScopedFileForRead(const QString &inputPath)
{
    if (inputPath.isEmpty()) {
        return inputPath;
    }

    @autoreleasepool {
        // Normalize file:// URLs vs plain filesystem paths
        QString localPath = inputPath;
        if (inputPath.startsWith(QStringLiteral("file://"))) {
            localPath = QUrl(inputPath).toLocalFile();
        }

        // If the file is already inside our own app sandbox container and readable, use it directly
        NSString *homeDir = NSHomeDirectory();
        QString qtHome = homeDir ? QString::fromNSString(homeDir) : QString();
        if (!qtHome.isEmpty() && localPath.startsWith(qtHome)) {
            QFile probe(localPath);
            if (probe.exists() && probe.open(QIODevice::ReadOnly)) {
                probe.close();
                return localPath;
            }
        }

        NSString *nsPath = localPath.toNSString();
        NSURL *url = [NSURL fileURLWithPath:nsPath];
        if (!url) {
            qWarning() << "KoIOSFileAccess: invalid URL for" << inputPath;
            return localPath;
        }

        BOOL scoped = [url startAccessingSecurityScopedResource];

        // Build deterministic per-path staging location preserving original filename & extension
        const QString cacheBase = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        const QByteArray hash = QCryptographicHash::hash(localPath.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
        const QString stageDir = cacheBase + QStringLiteral("/krita_ios_imports/") + QString::fromLatin1(hash);
        QDir().mkpath(stageDir);

        QString originalName = QFileInfo(localPath).fileName();
        if (originalName.isEmpty()) {
            originalName = QStringLiteral("imported_file");
        }
        const QString destPath = stageDir + QLatin1Char('/') + originalName;
        NSURL *destUrl = [NSURL fileURLWithPath:destPath.toNSString()];

        __block BOOL copiedOk = NO;
        __block NSError *copyError = nil;

        // Coordinate reading so iCloud Drive / File Provider items materialize cleanly
        NSFileCoordinator *coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
        NSError *coordError = nil;
        [coordinator coordinateReadingItemAtURL:url
                                        options:0
                                          error:&coordError
                                     byAccessor:^(NSURL *newURL) {
            NSFileManager *fm = [NSFileManager defaultManager];
            if ([fm fileExistsAtPath:destUrl.path]) {
                [fm removeItemAtURL:destUrl error:nil];
            }
            NSError *err = nil;
            if ([fm copyItemAtURL:newURL toURL:destUrl error:&err]) {
                copiedOk = YES;
            } else {
                // Fallback: direct NSData read/write (handles some virtual File Provider items)
                NSData *data = [NSData dataWithContentsOfURL:newURL options:NSDataReadingMappedIfSafe error:&err];
                if (data && [data writeToURL:destUrl atomically:YES]) {
                    copiedOk = YES;
                } else {
                    copyError = err;
                }
            }
        }];

        if (scoped) {
            [url stopAccessingSecurityScopedResource];
        }

        if (copiedOk && QFileInfo::exists(destPath)) {
            return destPath;
        }

        if (coordError) {
            qWarning() << "KoIOSFileAccess: NSFileCoordinator error for" << localPath
                       << QString::fromNSString(coordError.localizedDescription);
        }
        if (copyError) {
            qWarning() << "KoIOSFileAccess: copy failed for" << localPath
                       << QString::fromNSString(copyError.localizedDescription);
        }

        // Last resort: return original path if directly readable
        return localPath;
    }
}

QStringList stageSecurityScopedFilesForRead(const QStringList &inputPaths)
{
    QStringList staged;
    staged.reserve(inputPaths.size());
    for (const QString &p : inputPaths) {
        staged.append(stageSecurityScopedFileForRead(p));
    }
    return staged;
}

} // namespace KoIOSFileAccess
