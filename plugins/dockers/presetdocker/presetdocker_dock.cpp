/*
 *  SPDX-FileCopyrightText: 2009 Cyrille Berger <cberger@cberger.net>
 *
 *  SPDX-License-Identifier: LGPL-2.0-or-later
 */

#include "presetdocker_dock.h"

#include <QCheckBox>
#include <QDomDocument>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSlider>
#include <QVBoxLayout>

#include <klocalizedstring.h>

#include <KoCanvasBase.h>
#include <KoCanvasResourceProvider.h>
#include <KoFileDialog.h>
#include <KoID.h>

#include <KisGlobalResourcesInterface.h>
#include <KisResourceModel.h>
#include <KisResourceTypes.h>
#include <KisStorageModel.h>
#include <KisTagModel.h>

#include <brushengine/kis_paintop_preset.h>
#include <brushengine/kis_paintop_registry.h>
#include <brushengine/kis_paintop_settings.h>
#include <kis_abr_brush.h>
#include <kis_abr_brush_collection.h>

#include "KisMainWindow.h"
#include "KisViewManager.h"
#include "kis_canvas2.h"
#include "kis_paintop_box.h"
#include "kis_paintop_presets_chooser_popup.h"

namespace {

QImage renderAbrPresetThumbnail(const KisAbrBrushSP &brush)
{
    QImage thumb(200, 200, QImage::Format_ARGB32);
    thumb.fill(QColor(42, 42, 46));
    if (!brush) {
        return thumb;
    }

    QImage tip = brush->brushTipImage();
    if (tip.isNull()) {
        tip = brush->image();
    }
    if (!tip.isNull()) {
        // Render grayscale/alpha tip as bright white ink on dark card for legibility
        QImage scaled = tip.scaled(164, 164, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_ARGB32);
        QImage tinted(scaled.size(), QImage::Format_ARGB32);
        tinted.fill(Qt::transparent);
        QPainter tp(&tinted);
        tp.drawImage(0, 0, scaled);
        tp.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tp.fillRect(tinted.rect(), QColor(240, 240, 245));
        tp.end();

        QPainter p(&thumb);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QPoint pos((thumb.width() - tinted.width()) / 2,
                         (thumb.height() - tinted.height()) / 2);
        p.drawImage(pos, tinted);
    }
    return thumb;
}

QString sanitizePresetFilename(QString name)
{
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._ -]")), QStringLiteral("_"));
    name = name.trimmed();
    if (name.isEmpty()) {
        name = QStringLiteral("ABR_Brush");
    }
    return name;
}

} // namespace

PresetDockerDock::PresetDockerDock()
    : QDockWidget(i18nc("@title:window Brush presets chooser docker", "Brush Presets"))
    , m_canvas(0)
{
    QWidget *container = new QWidget(this);
    QVBoxLayout *rootLayout = new QVBoxLayout(container);
    rootLayout->setContentsMargins(2, 2, 2, 2);
    rootLayout->setSpacing(4);

    // Compact action strip: Import .ABR directly into ready-to-paint presets + Quick Brush controls
    QHBoxLayout *barLayout = new QHBoxLayout();
    barLayout->setContentsMargins(2, 0, 2, 0);
    barLayout->setSpacing(4);

    QPushButton *btnImportAbr = new QPushButton(i18n("Import .ABR..."), container);
    btnImportAbr->setToolTip(i18n("Import Photoshop .abr brush pack directly as ready-to-paint Krita brush presets"));
    connect(btnImportAbr, &QPushButton::clicked, this, &PresetDockerDock::slotImportAbrAsPresets);
    barLayout->addWidget(btnImportAbr);

    QPushButton *btnQuick = new QPushButton(i18n("Quick Tune"), container);
    btnQuick->setCheckable(true);
    btnQuick->setToolTip(i18n("Toggle quick pressure & spacing controls for the active brush"));
    barLayout->addWidget(btnQuick);

    rootLayout->addLayout(barLayout);

    // Collapsible Quick Brush Controls (Pressure Size/Opacity/Flow + Spacing)
    m_quickControlsPanel = new QWidget(container);
    m_quickControlsPanel->setVisible(false);
    QVBoxLayout *qLayout = new QVBoxLayout(m_quickControlsPanel);
    qLayout->setContentsMargins(4, 2, 4, 4);
    qLayout->setSpacing(4);

    QHBoxLayout *checksRow = new QHBoxLayout();
    checksRow->setSpacing(6);
    m_chkPressureSize = new QCheckBox(i18n("Size P"), m_quickControlsPanel);
    m_chkPressureOpacity = new QCheckBox(i18n("Opacity P"), m_quickControlsPanel);
    m_chkPressureFlow = new QCheckBox(i18n("Flow P"), m_quickControlsPanel);
    checksRow->addWidget(m_chkPressureSize);
    checksRow->addWidget(m_chkPressureOpacity);
    checksRow->addWidget(m_chkPressureFlow);
    qLayout->addLayout(checksRow);

    QHBoxLayout *spacingRow = new QHBoxLayout();
    spacingRow->setSpacing(4);
    spacingRow->addWidget(new QLabel(i18n("Spacing:"), m_quickControlsPanel));
    m_sliderSpacing = new QSlider(Qt::Horizontal, m_quickControlsPanel);
    m_sliderSpacing->setRange(1, 100);
    m_sliderSpacing->setValue(10);
    m_lblSpacingVal = new QLabel(QStringLiteral("0.10"), m_quickControlsPanel);
    m_lblSpacingVal->setMinimumWidth(34);
    spacingRow->addWidget(m_sliderSpacing, 1);
    spacingRow->addWidget(m_lblSpacingVal);
    qLayout->addLayout(spacingRow);

    rootLayout->addWidget(m_quickControlsPanel);

    connect(btnQuick, &QPushButton::toggled, m_quickControlsPanel, &QWidget::setVisible);
    connect(m_chkPressureSize, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_chkPressureOpacity, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_chkPressureFlow, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_sliderSpacing, &QSlider::valueChanged, this, &PresetDockerDock::slotQuickBrushControlChanged);

    m_presetChooser = new KisPaintOpPresetsChooserPopup(container);
    m_presetChooser->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    m_presetChooser->setResponsiveness(true);
    rootLayout->addWidget(m_presetChooser, 1);

    setWidget(container);
}

void PresetDockerDock::setCanvas(KoCanvasBase *canvas)
{
    setEnabled(canvas != 0);

    if (m_canvas) {
        m_canvas->disconnectCanvasObserver(this);
        m_presetChooser->disconnect(m_canvas->viewManager()->paintOpBox());
    }

    m_canvas = dynamic_cast<KisCanvas2*>(canvas);

    if (!m_canvas || !m_canvas->viewManager() || !m_canvas->resourceManager()) return;

    connect(m_presetChooser, SIGNAL(resourceSelected(KoResourceSP )),
            m_canvas->viewManager()->paintOpBox(), SLOT(resourceSelected(KoResourceSP )));
    connect(m_presetChooser, SIGNAL(resourceClicked(KoResourceSP )),
            m_canvas->viewManager()->paintOpBox(), SLOT(resourceSelected(KoResourceSP )));
    connect(canvas->resourceManager(), SIGNAL(canvasResourceChanged(int,QVariant)),
            this, SLOT(canvasResourceChanged(int,QVariant)));

    connect(m_canvas->viewManager()->mainWindow(), SIGNAL(themeChanged()), m_presetChooser, SLOT(slotThemeChanged()), Qt::UniqueConnection);
    m_presetChooser->slotThemeChanged();

    canvasResourceChanged(KoCanvasResource::CurrentPaintOpPreset);
}

void PresetDockerDock::canvasResourceChanged(int key, const QVariant& /*v*/)
{
    if (key == KoCanvasResource::CurrentPaintOpPreset) {
        if (m_canvas && m_canvas->resourceManager()) {
            if (sender()) sender()->blockSignals(true);
            KisPaintOpPresetSP preset = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
            if (preset) {
                m_presetChooser->canvasResourceChanged(preset);
                syncQuickBrushControls();
            }
            if (sender()) sender()->blockSignals(false);
        }
    }
}

void PresetDockerDock::syncQuickBrushControls()
{
    if (!m_canvas || !m_canvas->resourceManager()) {
        return;
    }
    KisPaintOpPresetSP preset = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
    if (!preset || !preset->settings()) {
        return;
    }

    m_syncingQuickControls = true;
    const KisPaintOpSettingsSP s = preset->settings();
    m_chkPressureSize->setChecked(s->getBool(QStringLiteral("PressureSize"), true));
    m_chkPressureOpacity->setChecked(s->getBool(QStringLiteral("PressureOpacity"), false));
    m_chkPressureFlow->setChecked(s->getBool(QStringLiteral("PressureFlow"), false));

    const QString brushDef = s->getString(QStringLiteral("brush_definition"));
    QDomDocument doc;
    double spacing = 0.10;
    if (!brushDef.isEmpty() && doc.setContent(brushDef)) {
        const QDomElement root = doc.documentElement();
        if (root.hasAttribute(QStringLiteral("spacing"))) {
            spacing = root.attribute(QStringLiteral("spacing")).toDouble();
        }
    }
    const int sliderVal = qBound(1, qRound(spacing * 100.0), 100);
    m_sliderSpacing->setValue(sliderVal);
    m_lblSpacingVal->setText(QString::number(sliderVal / 100.0, 'f', 2));
    m_syncingQuickControls = false;
}

void PresetDockerDock::slotQuickBrushControlChanged()
{
    if (m_syncingQuickControls || !m_canvas || !m_canvas->resourceManager()) {
        return;
    }
    KisPaintOpPresetSP preset = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
    if (!preset || !preset->settings()) {
        return;
    }

    KisPaintOpSettingsSP s = preset->settings();
    s->setProperty(QStringLiteral("PressureSize"), m_chkPressureSize->isChecked());
    s->setProperty(QStringLiteral("PressureOpacity"), m_chkPressureOpacity->isChecked());
    s->setProperty(QStringLiteral("PressureFlow"), m_chkPressureFlow->isChecked());

    const double spacing = m_sliderSpacing->value() / 100.0;
    m_lblSpacingVal->setText(QString::number(spacing, 'f', 2));

    const QString brushDef = s->getString(QStringLiteral("brush_definition"));
    QDomDocument doc;
    if (!brushDef.isEmpty() && doc.setContent(brushDef)) {
        QDomElement root = doc.documentElement();
        if (!root.isNull()) {
            root.setAttribute(QStringLiteral("spacing"), QString::number(spacing, 'f', 3));
            s->setProperty(QStringLiteral("brush_definition"), doc.toString());
        }
    }

    preset->setDirty(true);
    m_canvas->resourceManager()->setResource(KoCanvasResource::CurrentPaintOpPreset, QVariant::fromValue(preset));
}

void PresetDockerDock::slotImportAbrAsPresets()
{
    KoFileDialog dialog(this, KoFileDialog::OpenFiles, QStringLiteral("ImportAbrPresets"));
    dialog.setCaption(i18nc("@title:window", "Import Photoshop Brush Pack (.abr) as Presets"));
    dialog.setMimeTypeFilters(QStringList() << QStringLiteral("image/x-adobe-brushlibrary"));

    const QStringList files = dialog.filenames();
    if (files.isEmpty()) {
        return;
    }

    KisResourceModel presetModel(ResourceType::PaintOpPresets);
    KisTagModel tagModel(ResourceType::PaintOpPresets);

    int totalCreated = 0;
    QStringList importedPacks;

    for (const QString &abrPath : files) {
        const QFileInfo fi(abrPath);
        if (!fi.exists() || !fi.isReadable()) {
            continue;
        }

        // 1. Register the .abr storage so Krita's brush server can resolve the brush tips
        KisStorageModel::instance()->importStorage(abrPath, KisStorageModel::None);

        // 2. Load every brush tip from the .abr file and wrap it in a ready-to-paint .kpp preset
        KisAbrBrushCollection collection(abrPath);
        if (!collection.load()) {
            continue;
        }

        const QString packName = fi.completeBaseName();
        const QList<KisAbrBrushSP> tips = collection.brushes();
        QVector<KoResourceSP> createdPresets;
        createdPresets.reserve(tips.size());

        int index = 1;
        for (const KisAbrBrushSP &tip : tips) {
            if (!tip || !tip->valid()) {
                continue;
            }

            KisPaintOpPresetSP preset = KisPaintOpRegistry::instance()->defaultPreset(
                KoID(QStringLiteral("paintbrush")),
                KisGlobalResourcesInterface::instance());
            if (!preset || !preset->settings()) {
                continue;
            }

            KisPaintOpSettingsSP settings = preset->settings();

            // Embed the exact ABR brush tip definition into the preset
            QDomDocument dom;
            QDomElement brushElem = dom.createElement(QStringLiteral("Brush"));
            tip->toXML(dom, brushElem);
            dom.appendChild(brushElem);
            settings->setProperty(QStringLiteral("brush_definition"), dom.toString());

            // Sensible Apple Pencil pressure defaults for immediate painting
            settings->setProperty(QStringLiteral("PressureSize"), true);
            settings->setProperty(QStringLiteral("PressureOpacity"), true);
            settings->setProperty(QStringLiteral("PressureFlow"), false);

            QString tipLabel = tip->name().trimmed();
            if (tipLabel.isEmpty()) {
                tipLabel = QStringLiteral("%1_%2").arg(packName).arg(index);
            }
            const QString presetName = QStringLiteral("%1 - %2").arg(packName, tipLabel);
            preset->setName(presetName);
            preset->setFilename(sanitizePresetFilename(presetName) + QStringLiteral(".kpp"));
            preset->setImage(renderAbrPresetThumbnail(tip));
            preset->setValid(true);

            if (presetModel.addResource(preset)) {
                createdPresets.append(preset);
                ++totalCreated;
            }
            ++index;
        }

        if (!createdPresets.isEmpty()) {
            tagModel.addTag(packName, true, createdPresets);
            importedPacks.append(packName);
        }
    }

    if (totalCreated > 0) {
        QMessageBox::information(
            this,
            i18n("ABR Import Complete"),
            i18n("Imported %1 ready-to-paint brush presets into tag(s): %2.\n\nNo manual resaving needed — pick them directly from Brush Presets!",
                 totalCreated,
                 importedPacks.join(QStringLiteral(", "))));
    } else {
        QMessageBox::warning(
            this,
            i18n("ABR Import"),
            i18n("No brush tips could be imported from the selected .abr file(s)."));
    }
}
