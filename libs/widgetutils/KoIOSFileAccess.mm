/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "KoIOSFileAccess.h"

#import <Foundation/Foundation.h>
#import <PhotosUI/PhotosUI.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <memory>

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

static NSMutableArray *g_activePhotoPickers = nil;

@interface KisIOSPhotoPickerDelegate : NSObject <PHPickerViewControllerDelegate>
@property (nonatomic, copy) void (^completionBlock)(NSArray<NSString *> *paths);
@end

@implementation KisIOSPhotoPickerDelegate

- (void)picker:(PHPickerViewController *)picker didFinishPicking:(NSArray<PHPickerResult *> *)results API_AVAILABLE(ios(14.0))
{
    [picker dismissViewControllerAnimated:YES completion:nil];

    if (results.count == 0) {
        [g_activePhotoPickers removeObject:self];
        return;
    }

    const QString cacheBase = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString photoDir = cacheBase + QStringLiteral("/krita_ios_photos");
    QDir().mkpath(photoDir);
    NSString *nsPhotoDir = photoDir.toNSString();

    NSMutableArray<NSString *> *copiedPaths = [NSMutableArray arrayWithCapacity:results.count];
    dispatch_group_t group = dispatch_group_create();
    NSString *imageTypeId = UTTypeImage.identifier;

    for (PHPickerResult *res in results) {
        NSItemProvider *provider = res.itemProvider;
        if (![provider hasItemConformingToTypeIdentifier:imageTypeId]) {
            continue;
        }
        dispatch_group_enter(group);
        [provider loadFileRepresentationForTypeIdentifier:imageTypeId
                                        completionHandler:^(NSURL *url, NSError *error) {
            if (url && !error) {
                NSString *origName = url.lastPathComponent;
                if (origName.length == 0) {
                    origName = @"photo.png";
                }
                NSString *uniquePrefix = [[NSUUID UUID] UUIDString];
                NSString *destPath = [nsPhotoDir stringByAppendingPathComponent:
                    [NSString stringWithFormat:@"%@_%@", uniquePrefix, origName]];
                NSURL *destUrl = [NSURL fileURLWithPath:destPath];
                NSError *copyErr = nil;
                if ([[NSFileManager defaultManager] copyItemAtURL:url toURL:destUrl error:&copyErr]) {
                    @synchronized (copiedPaths) {
                        [copiedPaths addObject:destPath];
                    }
                }
            }
            dispatch_group_leave(group);
        }];
    }

    dispatch_group_notify(group, dispatch_get_main_queue(), ^{
        if (self.completionBlock) {
            self.completionBlock(copiedPaths);
        }
        [g_activePhotoPickers removeObject:self];
    });
}

@end

namespace KoIOSFileAccess {

void pickPhotosFromLibrary(std::function<void(const QStringList &)> callback)
{
    if (!callback) {
        return;
    }

    @autoreleasepool {
        if (@available(iOS 14.0, *)) {
            UIViewController *presenter = nil;
            for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
                if (![scene isKindOfClass:[UIWindowScene class]]) {
                    continue;
                }
                UIWindowScene *ws = (UIWindowScene *)scene;
                if (ws.activationState != UISceneActivationStateForegroundActive &&
                    ws.activationState != UISceneActivationStateForegroundInactive) {
                    continue;
                }
                for (UIWindow *w in ws.windows) {
                    if (w.isKeyWindow && w.rootViewController) {
                        presenter = w.rootViewController;
                        break;
                    }
                }
                if (!presenter && ws.windows.count > 0) {
                    presenter = ws.windows.firstObject.rootViewController;
                }
                if (presenter) {
                    break;
                }
            }

            while (presenter.presentedViewController) {
                presenter = presenter.presentedViewController;
            }
            if (!presenter) {
                qWarning() << "KoIOSFileAccess::pickPhotosFromLibrary: no presenting UIViewController found";
                return;
            }

            if (!g_activePhotoPickers) {
                g_activePhotoPickers = [NSMutableArray array];
            }

            PHPickerConfiguration *config = [[PHPickerConfiguration alloc] init];
            config.selectionLimit = 0; // allow selecting multiple photos at once
            config.filter = [PHPickerFilter imagesFilter];

            PHPickerViewController *picker = [[PHPickerViewController alloc] initWithConfiguration:config];
            KisIOSPhotoPickerDelegate *delegate = [[KisIOSPhotoPickerDelegate alloc] init];
            auto sharedCb = std::make_shared<std::function<void(const QStringList &)>>(std::move(callback));
            delegate.completionBlock = ^(NSArray<NSString *> *paths) {
                QStringList qtPaths;
                qtPaths.reserve(static_cast<int>(paths.count));
                for (NSString *p in paths) {
                    qtPaths.append(QString::fromNSString(p));
                }
                if (sharedCb && *sharedCb) {
                    (*sharedCb)(qtPaths);
                }
            };
            picker.delegate = delegate;
            [g_activePhotoPickers addObject:delegate];

            [presenter presentViewController:picker animated:YES completion:nil];
        }
    }
}

} // namespace KoIOSFileAccess
