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

void syncRootViewBounds(QWidget *mainWindow)
{
    @autoreleasepool {
        if (@available(iOS 13.0, *)) {
            Class textEffectsCls = NSClassFromString(@"UITextEffectsWindow");
            Class qiosViewCls = NSClassFromString(@"QIOSView");
            CGRect activeSceneBounds = CGRectZero;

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
                activeSceneBounds = sceneBounds;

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
                    if (rootView) {
                        if (!CGRectEqualToRect(rootView.frame, w.bounds)) {
                            rootView.frame = w.bounds;
                        }
                        // Force every top-level QIOSView hosted inside QIOSViewController's
                        // rootView to fill rootView.bounds (this is what manual window
                        // shrinking triggers via UIKit layoutSubviews on iPadOS).
                        for (UIView *sub in rootView.subviews) {
                            if (sub.hidden) {
                                continue;
                            }
                            if (!qiosViewCls || [sub isKindOfClass:qiosViewCls]) {
                                sub.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
                                if (!CGRectEqualToRect(sub.frame, rootView.bounds)) {
                                    sub.frame = rootView.bounds;
                                }
                                [sub setNeedsLayout];
                                [sub layoutIfNeeded];
                            }
                        }
                        [rootView setNeedsLayout];
                        [rootView layoutIfNeeded];
                    }
                }
            }

            // Directly synchronize KisMainWindow's backing QIOSView if available.
            // If Qt's QWidget size still lags behind the UIKit scene bounds on cold launch
            // (or after a modal/popup dismissal), perform a 1pt-then-exact frame nudge so
            // QIOSView::layoutSubviews fires QWindowSystemInterface::handleGeometryChange
            // automatically — identical to shrinking/expanding the iPad window, with no
            // Stage Manager or iPadOS 26 beta windowing required.
            if (mainWindow && mainWindow->windowHandle()) {
                const WId wid = mainWindow->windowHandle()->winId();
                if (wid) {
                    UIView *qtView = (__bridge UIView *)reinterpret_cast<void *>(wid);
                    UIView *host = qtView.superview;
                    CGRect target = (host && !CGRectIsEmpty(host.bounds)) ? host.bounds : activeSceneBounds;
                    if (qtView && !CGRectIsEmpty(target)) {
                        qtView.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
                        const bool frameMismatch = !CGRectEqualToRect(qtView.frame, target);
                        const bool qtSizeMismatch = (qAbs(mainWindow->width() - qRound(target.size.width)) > 24 ||
                                                     qAbs(mainWindow->height() - qRound(target.size.height)) > 48);
                        if (frameMismatch || qtSizeMismatch) {
                            CGRect nudge = target;
                            nudge.size.width = MAX(100.0, target.size.width - 1.0);
                            qtView.frame = nudge;
                            [qtView layoutIfNeeded];
                            qtView.frame = target;
                            [qtView setNeedsLayout];
                            [qtView layoutIfNeeded];
                        }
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
        syncRootViewBounds(guard.data());
        // Pass an empty QRect so KisMainWindow always queries Qt's own
        // QScreen::availableGeometry() (already scaled by QT_SCALE_FACTOR),
        // rather than raw UIKit points which mismatch when UI Scale != 100%.
        onBoundsChanged(QRect());
    };

    // Observe native UIKit lifecycle & orientation notifications so cold-launch
    // UIWindowScene geometry commits are applied immediately without manual shrinking.
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    NSArray<NSNotificationName> *names = @[
        UIWindowDidBecomeVisibleNotification,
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
            QTimer::singleShot(180, guard.data(), [trigger]() {
                trigger();
            });
        }];
        void *retainedToken = (__bridge_retained void *)token;
        new IOSObserverCleanup(retainedToken, mainWindow);
    }

    // Post-launch settle passes to catch asynchronous iPadOS windowing & splash-close commits
    QTimer::singleShot(50, mainWindow, [trigger]() { trigger(); });
    QTimer::singleShot(200, mainWindow, [trigger]() { trigger(); });
    QTimer::singleShot(600, mainWindow, [trigger]() { trigger(); });
    QTimer::singleShot(1200, mainWindow, [trigger]() { trigger(); });
}

} // namespace KisIOSWindowHelper
