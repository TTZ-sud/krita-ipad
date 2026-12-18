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

void syncRootViewBounds()
{
    @autoreleasepool {
        if (@available(iOS 13.0, *)) {
            Class textEffectsCls = NSClassFromString(@"UITextEffectsWindow");
            for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
                if (![scene isKindOfClass:[UIWindowScene class]]) {
                    continue;
                }
                UIWindowScene *ws = (UIWindowScene *)scene;
                if (ws.activationState != UISceneActivationStateForegroundActive &&
                    ws.activationState != UISceneActivationStateForegroundInactive) {
                    continue;
                }
                const CGRect sceneBounds = ws.coordinateSpace.bounds;
                if (CGRectIsEmpty(sceneBounds)) {
                    continue;
                }
                for (UIWindow *w in ws.windows) {
                    if (w.hidden) {
                        continue;
                    }
                    if (textEffectsCls && [w isKindOfClass:textEffectsCls]) {
                        continue;
                    }
                    if (!CGRectEqualToRect(w.bounds, sceneBounds)) {
                        w.frame = sceneBounds;
                    }
                    UIView *rootView = w.rootViewController.view;
                    if (rootView && !CGRectEqualToRect(rootView.frame, w.bounds)) {
                        rootView.frame = w.bounds;
                        [rootView setNeedsLayout];
                        [rootView layoutIfNeeded];
                    }
                }
            }
        }
    }
}

void dismissKeyboard()
{
    @autoreleasepool {
        [[UIApplication sharedApplication] sendAction:@selector(resignFirstResponder)
                                                   to:nil
                                                 from:nil
                                             forEvent:nil];
        if (@available(iOS 13.0, *)) {
            for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
                if ([scene isKindOfClass:[UIWindowScene class]]) {
                    UIWindowScene *ws = (UIWindowScene *)scene;
                    for (UIWindow *w in ws.windows) {
                        [w endEditing:YES];
                    }
                }
            }
        }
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
        syncRootViewBounds();
        // Pass an empty QRect so KisMainWindow always queries Qt's own
        // QScreen::availableGeometry() (already scaled by QT_SCALE_FACTOR),
        // rather than raw UIKit points which mismatch when UI Scale != 100%.
        onBoundsChanged(QRect());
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
