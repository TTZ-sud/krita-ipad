/*
 *  SPDX-FileCopyrightText: 2009 Cyrille Berger <cberger@cberger.net>
 *
 *  SPDX-License-Identifier: LGPL-2.0-or-later
 */

#ifndef _PRESETDOCKER_DOCK_H_
#define _PRESETDOCKER_DOCK_H_

#include <QPointer>
#include <QDockWidget>
#include <KoCanvasObserverBase.h>
#include <kis_canvas2.h>

class KisPaintOpPresetsChooserPopup;
class QWidget;
class QCheckBox;
class QSlider;
class QLabel;

class PresetDockerDock : public QDockWidget, public KoCanvasObserverBase {
    Q_OBJECT
public:
    PresetDockerDock( );
    QString observerName() override { return "PresetDockerDock"; }
    void setCanvas(KoCanvasBase *canvas) override;
    void unsetCanvas() override { m_canvas = 0; setEnabled(false);}
public Q_SLOTS:
    void canvasResourceChanged(int key = 0, const QVariant& v = QVariant());
    Q_INVOKABLE void importAbrFile(const QString &abrPath);
private Q_SLOTS:
    void slotImportAbrAsPresets();
    void slotOpenPhotoshopBrushSettings();
    void slotQuickBrushControlChanged();
    void slotDuplicateActivePreset();
    void slotSaveActivePreset();
    void syncQuickBrushControls();
private:
    void importAbrFiles(const QStringList &files);
    QPointer<KisCanvas2> m_canvas;
    KisPaintOpPresetsChooserPopup* m_presetChooser;
    QWidget *m_quickControlsPanel {nullptr};
    QCheckBox *m_chkPressureSize {nullptr};
    QCheckBox *m_chkPressureOpacity {nullptr};
    QCheckBox *m_chkPressureFlow {nullptr};
    QCheckBox *m_chkTiltAngle {nullptr};
    QSlider *m_sliderSpacing {nullptr};
    QLabel *m_lblSpacingVal {nullptr};
    QSlider *m_sliderRoundness {nullptr};
    QLabel *m_lblRoundnessVal {nullptr};
    QSlider *m_sliderAngle {nullptr};
    QLabel *m_lblAngleVal {nullptr};
    QSlider *m_sliderScatter {nullptr};
    QLabel *m_lblScatterVal {nullptr};
    bool m_syncingQuickControls {false};
};


#endif
