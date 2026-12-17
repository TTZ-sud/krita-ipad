/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "KisIOSWindowHelper.h"

#import <UIKit/UIKit.h>

#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <QWindow>

namespace {
class IOSObserverCleanup : public QObject
{
public:
    IOSObserverCleanup(void *retainedToken, QObject *parent)
        : QObject(parent)
        , m_retainedToken(retainedToken)
    {}
    ~IOSObserverCleanup() override
    {
        if (m_retainedToken) {
            id obs = (__bridge_transfer id)m_retainedToken;
            [[NSNotificationCenter defaultCenter] removeObserver:obs];
            m_retainedToken = nullptr;
        }
    }
private:
    void *m_retainedToken {nullptr};
};
} // namespace

namespace KisIOSWindowHelper {

QRect currentWindowSceneBounds()
{
    @autoreleasepool {
        CGRect bounds = CGRectZero;
        if (@available(iOS 13.0, *)) {
            NSSet<UIScene *> *scenes = [UIApplication sharedApplication].connectedScenes;
            for (UIScene *scene in scenes) {
                if ([scene isKindOfClass:[UIWindowScene class]]) {
                    UIWindowScene *ws = (UIWindowScene *)scene;
                    if (ws.activationState == UISceneActivationStateForegroundActive ||
                        ws.activationState == UISceneActivationStateForegroundInactive) {
                        for (UIWindow *w in ws.windows) {
                            if (w.isKeyWindow && !CGRectIsEmpty(w.bounds)) {
                                bounds = w.bounds;
                                break;
                            }
                        }
                        if (CGRectIsEmpty(bounds) && !CGRectIsEmpty(ws.coordinateSpace.bounds)) {
                            bounds = ws.coordinateSpace.bounds;
                        }
                        if (!CGRectIsEmpty(bounds)) {
                            break;
                        }
                    }
                }
            }
        }
        if (CGRectIsEmpty(bounds)) {
            bounds = [UIScreen mainScreen].bounds;
        }
        return QRect(qRound(bounds.origin.x),
                     qRound(bounds.origin.y),
                     qRound(bounds.size.width),
                     qRound(bounds.size.height));
    }
}

void installSceneGeometryObserver(QWidget *mainWindow, std::function<void(const QRect &)> onBoundsChanged)
{
    if (!mainWindow || !onBoundsChanged) {
        return;
    }

    QPointer<QWidget> guard(mainWindow);
    auto trigger = [guard, onBoundsChanged]() {
        if (!guard) {
            return;
        }
        const QRect r = currentWindowSceneBounds();
        if (r.isValid() && r.width() > 200 && r.height() > 200) {
            onBoundsChanged(r);
        }
    };

    // Observe native UIKit lifecycle & orientation notifications so cold-launch
    // UIWindowScene geometry commits are applied immediately without manual shrinking.
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    NSArray<NSNotificationName> *names = @[
        UIWindowDidBecomeKeyNotification,
        UIApplicationDidBecomeActiveNotification,
        UIDeviceOrientationDidChangeNotification
    ];

    for (NSNotificationName name in names) {
        id token = [nc addObserverForName:name
                                   object:nil
                                    queue:[NSOperationQueue mainQueue]
                               usingBlock:^(NSNotification *) {
            QTimer::singleShot(30, guard.data(), [trigger]() {
                trigger();
            });
        }];
        void *retainedToken = (__bridge_retained void *)token;
        new IOSObserverCleanup(retainedToken, mainWindow);
    }

    // Post-launch settle passes to catch asynchronous iPadOS 26 windowing commits
    QTimer::singleShot(120, mainWindow, [trigger]() { trigger(); });
    QTimer::singleShot(450, mainWindow, [trigger]() { trigger(); });
}

} // namespace KisIOSWindowHelper
