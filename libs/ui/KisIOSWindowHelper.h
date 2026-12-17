/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KISIOSWINDOWHELPER_H
#define KISIOSWINDOWHELPER_H

#include <QRect>
#include <functional>

class QWidget;

namespace KisIOSWindowHelper {

/**
 * Returns the live UIWindowScene / keyWindow bounds in logical points (accounting for
 * iPadOS 26 windowing, Stage Manager, Split View, and orientation), falling back to
 * UIScreen.mainScreen.bounds if the scene has not yet attached.
 */
QRect currentWindowSceneBounds();

/**
 * Installs UIKit observers (UIWindowDidBecomeKeyNotification, UIApplicationDidBecomeActiveNotification,
 * UIDeviceOrientationDidChangeNotification) that invoke `onBoundsChanged` whenever iPadOS
 * commits or changes window geometry so Qt rescales immediately without manual window shrinking.
 */
void installSceneGeometryObserver(QWidget *mainWindow, std::function<void(const QRect &)> onBoundsChanged);

} // namespace KisIOSWindowHelper

#endif // KISIOSWINDOWHELPER_H
