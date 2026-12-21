/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KISIOSWINDOWHELPER_H
#define KISIOSWINDOWHELPER_H

#include <QRect>
#include <functional>
#include <kritaui_export.h>

class QWidget;

namespace KisIOSWindowHelper {

KRITAUI_EXPORT QRect currentWindowSceneBounds();
KRITAUI_EXPORT void syncRootViewBounds(QWidget *mainWindow = nullptr);
KRITAUI_EXPORT void dismissKeyboard();
KRITAUI_EXPORT void installSceneGeometryObserver(QWidget *mainWindow, std::function<void(const QRect &)> onBoundsChanged);

} // namespace KisIOSWindowHelper

#endif // KISIOSWINDOWHELPER_H
