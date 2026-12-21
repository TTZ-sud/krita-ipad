/*
 *  SPDX-FileCopyrightText: 2009 Cyrille Berger <cberger@cberger.net>
 *
 *  SPDX-License-Identifier: LGPL-2.0-or-later
 */

#include "presetdocker_dock.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QtEndian>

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

struct AbrBrushMeta {
    QString displayName;
    QString groupName;
};

/**
 * Safely scans Photoshop ABR v6+ `8BIMdesc` sections to recover real brush names (`Nm  `),
 * `sampledData` UUID mappings, and Photoshop CC brush folder/group names (`Grps`/`Brsh`)
 * so imported brushes preserve both their names and group hierarchy as Krita tags.
 */
QHash<QString, AbrBrushMeta> parseAbrDescMetadata(const QString &abrPath, QStringList *outOrderedGroups)
{
    QHash<QString, AbrBrushMeta> metaByUuid;
    QFile f(abrPath);
    if (!f.open(QIODevice::ReadOnly)) {
        return metaByUuid;
    }
    const QByteArray raw = f.read(32 * 1024 * 1024); // cap safely at 32 MiB
    f.close();

    const int descPos = raw.indexOf("8BIMdesc");
    if (descPos < 0 || descPos + 12 > raw.size()) {
        return metaByUuid;
    }

    const int blockLen = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(raw.constData() + descPos + 8));
    const int blockStart = descPos + 12;
    const int blockEnd = qMin(raw.size(), blockStart + qMax(0, blockLen));

    auto readUtf16BE = [&](int offset, int *nextOffset) -> QString {
        if (offset < blockStart || offset + 4 > blockEnd) {
            return QString();
        }
        const quint32 charCount = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(raw.constData() + offset));
        const int byteLen = static_cast<int>(charCount) * 2;
        if (charCount == 0 || charCount > 256 || offset + 4 + byteLen > blockEnd) {
            return QString();
        }
        QString out;
        out.reserve(static_cast<int>(charCount));
        for (quint32 i = 0; i < charCount; ++i) {
            const quint16 ch = qFromBigEndian<quint16>(
                reinterpret_cast<const uchar *>(raw.constData() + offset + 4 + static_cast<int>(i) * 2));
            if (ch != 0) {
                out.append(QChar(ch));
            }
        }
        if (nextOffset) {
            *nextOffset = offset + 4 + byteLen;
        }
        return out.trimmed();
    };

    // Walk `Nm  TEXT` and `sampledDataTEXT` tokens in document order to associate each brush
    // UUID with its display name and nearest enclosing folder name.
    QString currentGroup;
    QString lastBrushName;
    int cursor = blockStart;
    while (cursor + 12 < blockEnd) {
        const int nmIdx = raw.indexOf("Nm  TEXT", cursor);
        const int sdIdx = raw.indexOf("sampledDataTEXT", cursor);
        const int grpIdx = raw.indexOf("Brsh", cursor);
        Q_UNUSED(grpIdx);

        if (nmIdx < 0 && sdIdx < 0) {
            break;
        }
        if (nmIdx >= 0 && (sdIdx < 0 || nmIdx < sdIdx)) {
            int after = nmIdx + 8;
            const QString name = readUtf16BE(nmIdx + 8, &after);
            if (!name.isEmpty()) {
                // Check if this `Nm  TEXT` is followed closely by a `BrshVlLs` (group folder)
                const int probeEnd = qMin(blockEnd, after + 48);
                const QByteArray lookahead = raw.mid(after, probeEnd - after);
                if (lookahead.contains("BrshVlLs") || lookahead.contains("subGrps")) {
                    currentGroup = name;
                    if (outOrderedGroups && !outOrderedGroups->contains(currentGroup)) {
                        outOrderedGroups->append(currentGroup);
                    }
                } else {
                    lastBrushName = name;
                }
            }
            cursor = qMax(nmIdx + 8, after);
        } else {
            int after = sdIdx + 15;
            const QString uuid = readUtf16BE(sdIdx + 15, &after);
            if (!uuid.isEmpty()) {
                AbrBrushMeta m;
                m.displayName = lastBrushName;
                m.groupName = currentGroup;
                metaByUuid.insert(uuid, m);
            }
            cursor = qMax(sdIdx + 15, after);
        }
    }
    return metaByUuid;
}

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

    // Compact action strip: Import .ABR (with groups!) + Quick Brush Tune
    QHBoxLayout *barLayout = new QHBoxLayout();
    barLayout->setContentsMargins(2, 0, 2, 0);
    barLayout->setSpacing(4);

    QPushButton *btnImportAbr = new QPushButton(i18n("Import .ABR"), container);
    btnImportAbr->setToolTip(i18n("Import Photoshop .abr brush pack (including brush groups) directly as ready-to-paint presets"));
    connect(btnImportAbr, &QPushButton::clicked, this, &PresetDockerDock::slotImportAbrAsPresets);
    barLayout->addWidget(btnImportAbr);

    QPushButton *btnPsBrush = new QPushButton(i18n("PS Brush"), container);
    btnPsBrush->setToolTip(i18n("Open Photoshop-1:1 Brush Settings (Tip Shape, Shape Dynamics, Scattering, Texture, Dual Brush, Color Dynamics, Transfer, Options)"));
    connect(btnPsBrush, &QPushButton::clicked, this, &PresetDockerDock::slotOpenPhotoshopBrushSettings);
    barLayout->addWidget(btnPsBrush);

    QPushButton *btnQuick = new QPushButton(i18n("Tune"), container);
    btnQuick->setCheckable(true);
    btnQuick->setToolTip(i18n("Toggle quick brush controls"));
    barLayout->addWidget(btnQuick);

    rootLayout->addLayout(barLayout);

    // Expanded Touch-Friendly Brush Customization Panel
    m_quickControlsPanel = new QWidget(container);
    m_quickControlsPanel->setVisible(false);
    QVBoxLayout *qLayout = new QVBoxLayout(m_quickControlsPanel);
    qLayout->setContentsMargins(4, 2, 4, 4);
    qLayout->setSpacing(4);

    QHBoxLayout *checksRow1 = new QHBoxLayout();
    checksRow1->setSpacing(6);
    m_chkPressureSize = new QCheckBox(i18n("Size P"), m_quickControlsPanel);
    m_chkPressureOpacity = new QCheckBox(i18n("Opacity P"), m_quickControlsPanel);
    checksRow1->addWidget(m_chkPressureSize);
    checksRow1->addWidget(m_chkPressureOpacity);
    qLayout->addLayout(checksRow1);

    QHBoxLayout *checksRow2 = new QHBoxLayout();
    checksRow2->setSpacing(6);
    m_chkPressureFlow = new QCheckBox(i18n("Flow P"), m_quickControlsPanel);
    m_chkTiltAngle = new QCheckBox(i18n("Tilt Rot"), m_quickControlsPanel);
    checksRow2->addWidget(m_chkPressureFlow);
    checksRow2->addWidget(m_chkTiltAngle);
    qLayout->addLayout(checksRow2);

    auto addSlider = [&](const QString &label, int minV, int maxV, int defV, QSlider *&sliderOut, QLabel *&lblOut) {
        QHBoxLayout *row = new QHBoxLayout();
        row->setSpacing(4);
        QLabel *nameLbl = new QLabel(label, m_quickControlsPanel);
        nameLbl->setMinimumWidth(52);
        sliderOut = new QSlider(Qt::Horizontal, m_quickControlsPanel);
        sliderOut->setRange(minV, maxV);
        sliderOut->setValue(defV);
        lblOut = new QLabel(QString::number(defV), m_quickControlsPanel);
        lblOut->setMinimumWidth(34);
        row->addWidget(nameLbl);
        row->addWidget(sliderOut, 1);
        row->addWidget(lblOut);
        qLayout->addLayout(row);
    };

    addSlider(i18n("Spacing:"), 1, 100, 10, m_sliderSpacing, m_lblSpacingVal);
    addSlider(i18n("Round:"), 10, 100, 100, m_sliderRoundness, m_lblRoundnessVal);
    addSlider(i18n("Angle:"), 0, 360, 0, m_sliderAngle, m_lblAngleVal);
    addSlider(i18n("Scatter:"), 0, 100, 0, m_sliderScatter, m_lblScatterVal);

    QHBoxLayout *presetActionsRow = new QHBoxLayout();
    presetActionsRow->setSpacing(4);
    QPushButton *btnDup = new QPushButton(i18n("Duplicate"), m_quickControlsPanel);
    QPushButton *btnSave = new QPushButton(i18n("Save Brush"), m_quickControlsPanel);
    presetActionsRow->addWidget(btnDup);
    presetActionsRow->addWidget(btnSave);
    qLayout->addLayout(presetActionsRow);

    rootLayout->addWidget(m_quickControlsPanel);

    connect(btnQuick, &QPushButton::toggled, m_quickControlsPanel, &QWidget::setVisible);
    connect(m_chkPressureSize, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_chkPressureOpacity, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_chkPressureFlow, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_chkTiltAngle, &QCheckBox::toggled, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_sliderSpacing, &QSlider::valueChanged, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_sliderRoundness, &QSlider::valueChanged, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_sliderAngle, &QSlider::valueChanged, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(m_sliderScatter, &QSlider::valueChanged, this, &PresetDockerDock::slotQuickBrushControlChanged);
    connect(btnDup, &QPushButton::clicked, this, &PresetDockerDock::slotDuplicateActivePreset);
    connect(btnSave, &QPushButton::clicked, this, &PresetDockerDock::slotSaveActivePreset);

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
    m_chkTiltAngle->setChecked(s->getBool(QStringLiteral("PressureRotation"), false));

    const QString brushDef = s->getString(QStringLiteral("brush_definition"));
    QDomDocument doc;
    double spacing = 0.10;
    double angle = 0.0;
    double ratio = 1.0;
    if (!brushDef.isEmpty() && doc.setContent(brushDef)) {
        const QDomElement root = doc.documentElement();
        if (root.hasAttribute(QStringLiteral("spacing"))) {
            spacing = root.attribute(QStringLiteral("spacing")).toDouble();
        }
        if (root.hasAttribute(QStringLiteral("angle"))) {
            angle = root.attribute(QStringLiteral("angle")).toDouble();
        }
        QDomElement maskGen = root.firstChildElement(QStringLiteral("MaskGenerator"));
        if (!maskGen.isNull() && maskGen.hasAttribute(QStringLiteral("ratio"))) {
            ratio = maskGen.attribute(QStringLiteral("ratio")).toDouble();
        }
    }

    const int spacingVal = qBound(1, qRound(spacing * 100.0), 100);
    m_sliderSpacing->setValue(spacingVal);
    m_lblSpacingVal->setText(QString::number(spacingVal / 100.0, 'f', 2));

    const int roundVal = qBound(10, qRound(ratio * 100.0), 100);
    m_sliderRoundness->setValue(roundVal);
    m_lblRoundnessVal->setText(QString::number(roundVal) + QLatin1Char('%'));

    const int angleVal = qBound(0, qRound(angle), 360);
    m_sliderAngle->setValue(angleVal);
    m_lblAngleVal->setText(QString::number(angleVal) + QStringLiteral("°"));

    const bool scatterOn = s->getBool(QStringLiteral("PressureScatter"), false);
    const int scatterVal = scatterOn ? qBound(0, qRound(s->getDouble(QStringLiteral("ScatterValue"), 0.0) * 20.0), 100) : 0;
    m_sliderScatter->setValue(scatterVal);
    m_lblScatterVal->setText(QString::number(scatterVal) + QLatin1Char('%'));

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
    s->setProperty(QStringLiteral("PressureRotation"), m_chkTiltAngle->isChecked());

    const double spacing = m_sliderSpacing->value() / 100.0;
    const double ratio = m_sliderRoundness->value() / 100.0;
    const double angle = m_sliderAngle->value();
    const int scatterPct = m_sliderScatter->value();

    m_lblSpacingVal->setText(QString::number(spacing, 'f', 2));
    m_lblRoundnessVal->setText(QString::number(m_sliderRoundness->value()) + QLatin1Char('%'));
    m_lblAngleVal->setText(QString::number(m_sliderAngle->value()) + QStringLiteral("°"));
    m_lblScatterVal->setText(QString::number(scatterPct) + QLatin1Char('%'));

    s->setProperty(QStringLiteral("PressureScatter"), scatterPct > 0);
    s->setProperty(QStringLiteral("ScatterValue"), scatterPct / 20.0);

    const QString brushDef = s->getString(QStringLiteral("brush_definition"));
    QDomDocument doc;
    if (!brushDef.isEmpty() && doc.setContent(brushDef)) {
        QDomElement root = doc.documentElement();
        if (!root.isNull()) {
            root.setAttribute(QStringLiteral("spacing"), QString::number(spacing, 'f', 3));
            root.setAttribute(QStringLiteral("angle"), QString::number(angle, 'f', 1));
            QDomElement maskGen = root.firstChildElement(QStringLiteral("MaskGenerator"));
            if (!maskGen.isNull()) {
                maskGen.setAttribute(QStringLiteral("ratio"), QString::number(ratio, 'f', 3));
            }
            s->setProperty(QStringLiteral("brush_definition"), doc.toString());
        }
    }

    preset->setDirty(true);
    m_canvas->resourceManager()->setResource(KoCanvasResource::CurrentPaintOpPreset, QVariant::fromValue(preset));
}

void PresetDockerDock::slotDuplicateActivePreset()
{
    if (!m_canvas || !m_canvas->resourceManager()) {
        return;
    }
    KisPaintOpPresetSP current = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
    if (!current) {
        return;
    }
    bool ok = false;
    const QString newName = QInputDialog::getText(
        this,
        i18n("Duplicate Brush Preset"),
        i18n("New brush name:"),
        QLineEdit::Normal,
        current->name() + QStringLiteral(" Copy"),
        &ok).trimmed();
    if (!ok || newName.isEmpty()) {
        return;
    }

    KisPaintOpPresetSP copy = current->clone().dynamicCast<KisPaintOpPreset>();
    if (!copy) {
        return;
    }
    copy->setName(newName);
    copy->setFilename(sanitizePresetFilename(newName) + QStringLiteral(".kpp"));
    copy->setValid(true);

    KisResourceModel presetModel(ResourceType::PaintOpPresets);
    if (presetModel.addResource(copy)) {
        m_canvas->resourceManager()->setResource(KoCanvasResource::CurrentPaintOpPreset, QVariant::fromValue(copy));
    }
}

void PresetDockerDock::slotSaveActivePreset()
{
    if (!m_canvas || !m_canvas->resourceManager()) {
        return;
    }
    KisPaintOpPresetSP current = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
    if (!current) {
        return;
    }
    KisResourceModel presetModel(ResourceType::PaintOpPresets);
    if (presetModel.updateResource(current)) {
        current->setDirty(false);
        QMessageBox::information(this, i18n("Brush Saved"), i18n("Saved changes to '%1'.", current->name()));
    } else {
        slotDuplicateActivePreset();
    }
}

void PresetDockerDock::slotImportAbrAsPresets()
{
    KoFileDialog dialog(this, KoFileDialog::OpenFiles, QStringLiteral("ImportAbrPresets"));
    dialog.setCaption(i18nc("@title:window", "Import Photoshop Brush Pack (.abr) as Presets"));
    dialog.setMimeTypeFilters(QStringList() << QStringLiteral("image/x-adobe-brushlibrary"));

    const QStringList files = dialog.filenames();
    if (!files.isEmpty()) {
        importAbrFiles(files);
    }
}

void PresetDockerDock::importAbrFile(const QString &abrPath)
{
    if (!abrPath.isEmpty()) {
        importAbrFiles(QStringList() << abrPath);
    }
}

void PresetDockerDock::importAbrFiles(const QStringList &files)
{
    if (files.isEmpty()) {
        return;
    }

    KisResourceModel presetModel(ResourceType::PaintOpPresets);
    KisTagModel tagModel(ResourceType::PaintOpPresets);

    int totalCreated = 0;
    QStringList importedTags;

    for (const QString &abrPath : files) {
        const QFileInfo fi(abrPath);
        if (!fi.exists() || !fi.isReadable()) {
            continue;
        }

        // 1. Register the .abr storage so Krita's brush server can resolve the brush tips
        KisStorageModel::instance()->importStorage(abrPath, KisStorageModel::None);

        // 2. Parse Photoshop `8BIMdesc` metadata for brush group folders & real brush names
        QStringList discoveredGroups;
        const QHash<QString, AbrBrushMeta> descMeta = parseAbrDescMetadata(abrPath, &discoveredGroups);

        // 3. Load every brush tip from the .abr file and wrap it in a ready-to-paint .kpp preset
        KisAbrBrushCollection collection(abrPath);
        if (!collection.load()) {
            continue;
        }

        const QString packName = fi.completeBaseName();
        const QList<KisAbrBrushSP> tips = collection.brushes();
        QVector<KoResourceSP> allPackPresets;
        QMap<QString, QVector<KoResourceSP>> presetsByGroup;
        allPackPresets.reserve(tips.size());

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

            QDomDocument dom;
            QDomElement brushElem = dom.createElement(QStringLiteral("Brush"));
            tip->toXML(dom, brushElem);
            dom.appendChild(brushElem);
            settings->setProperty(QStringLiteral("brush_definition"), dom.toString());

            // Sensible Apple Pencil pressure defaults for immediate painting
            settings->setProperty(QStringLiteral("PressureSize"), true);
            settings->setProperty(QStringLiteral("PressureOpacity"), true);
            settings->setProperty(QStringLiteral("PressureFlow"), false);

            // Match tip UUID/name against Photoshop `8BIMdesc` group & display name metadata
            QString groupName;
            QString tipLabel = tip->name().trimmed();
            for (auto it = descMeta.constBegin(); it != descMeta.constEnd(); ++it) {
                if (tip->filename().contains(it.key(), Qt::CaseInsensitive) ||
                    tipLabel.contains(it.key(), Qt::CaseInsensitive)) {
                    if (!it.value().displayName.isEmpty()) {
                        tipLabel = it.value().displayName;
                    }
                    groupName = it.value().groupName;
                    break;
                }
            }
            if (tipLabel.isEmpty()) {
                tipLabel = QStringLiteral("%1_%2").arg(packName).arg(index);
            }

            const QString presetName = groupName.isEmpty()
                ? QStringLiteral("%1 - %2").arg(packName, tipLabel)
                : QStringLiteral("%1 / %2").arg(groupName, tipLabel);
            preset->setName(presetName);
            preset->setFilename(sanitizePresetFilename(presetName) + QStringLiteral(".kpp"));
            preset->setImage(renderAbrPresetThumbnail(tip));
            preset->setValid(true);

            if (presetModel.addResource(preset)) {
                allPackPresets.append(preset);
                if (!groupName.isEmpty()) {
                    presetsByGroup[groupName].append(preset);
                }
                ++totalCreated;
            }
            ++index;
        }

        if (!allPackPresets.isEmpty()) {
            tagModel.addTag(packName, true, allPackPresets);
            importedTags.append(packName);
            for (auto git = presetsByGroup.constBegin(); git != presetsByGroup.constEnd(); ++git) {
                const QString groupTag = QStringLiteral("%1 - %2").arg(packName, git.key());
                tagModel.addTag(groupTag, true, git.value());
                importedTags.append(groupTag);
            }
        }
    }

    if (totalCreated > 0) {
        QMessageBox::information(
            this,
            i18n("ABR Import Complete"),
            i18n("Imported %1 ready-to-paint brush presets into tag(s):\n%2\n\nAll Photoshop brush groups were organized automatically — ready to paint immediately!",
                 totalCreated,
                 importedTags.join(QStringLiteral(", "))));
    } else {
        QMessageBox::warning(
            this,
            i18n("ABR Import"),
            i18n("No brush tips could be imported from the selected .abr file(s)."));
    }
}

void PresetDockerDock::slotOpenPhotoshopBrushSettings()
{
    if (!m_canvas || !m_canvas->resourceManager()) {
        return;
    }
    KisPaintOpPresetSP preset = m_canvas->resourceManager()->resource(KoCanvasResource::CurrentPaintOpPreset).value<KisPaintOpPresetSP>();
    if (!preset || !preset->settings()) {
        QMessageBox::information(this, i18n("Brush Settings"), i18n("Select a brush preset first."));
        return;
    }

    KisPaintOpSettingsSP settings = preset->settings();

    // Parse current Brush XML definition
    QDomDocument dom;
    QDomElement brushElem;
    const QString brushXml = settings->getString(QStringLiteral("brush_definition"));
    if (!brushXml.isEmpty() && dom.setContent(brushXml)) {
        brushElem = dom.documentElement();
    }
    QDomElement maskGen = brushElem.firstChildElement(QStringLiteral("MaskGenerator"));

    QDialog dlg(this);
    dlg.setWindowTitle(i18n("Brush Settings — %1", preset->name()));
    dlg.resize(680, 520);

    QVBoxLayout *outer = new QVBoxLayout(&dlg);
    outer->setContentsMargins(8, 8, 8, 8);
    outer->setSpacing(6);

    QHBoxLayout *body = new QHBoxLayout();
    body->setSpacing(8);

    // Left sidebar: exact Photoshop Brush Settings checklist
    QListWidget *sidebar = new QListWidget(&dlg);
    sidebar->setFixedWidth(180);
    const QStringList sections = {
        i18n("Brush Tip Shape"),
        i18n("Shape Dynamics"),
        i18n("Scattering"),
        i18n("Texture"),
        i18n("Dual Brush"),
        i18n("Color Dynamics"),
        i18n("Transfer"),
        i18n("Options (Build-up / Wet)")
    };
    const QList<bool> checkable = { false, true, true, true, true, true, true, false };
    QList<bool> initialChecked = {
        true,
        settings->getBool(QStringLiteral("PressureSize"), false) || settings->getBool(QStringLiteral("PressureRotation"), false),
        settings->getBool(QStringLiteral("PressureScatter"), false) || settings->getDouble(QStringLiteral("Scatter/strength"), 0.0) > 0.01,
        settings->getBool(QStringLiteral("Texture/Pattern/Enabled"), false),
        settings->getBool(QStringLiteral("MaskedBrushEnabled"), false),
        settings->getBool(QStringLiteral("PressureHue"), false) || settings->getBool(QStringLiteral("PressureSaturation"), false),
        settings->getBool(QStringLiteral("PressureOpacity"), false) || settings->getBool(QStringLiteral("PressureFlow"), false),
        true
    };
    for (int i = 0; i < sections.size(); ++i) {
        QListWidgetItem *item = new QListWidgetItem(sections[i], sidebar);
        if (checkable[i]) {
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(initialChecked[i] ? Qt::Checked : Qt::Unchecked);
        }
    }
    sidebar->setCurrentRow(0);
    body->addWidget(sidebar);

    QStackedWidget *stack = new QStackedWidget(&dlg);
    body->addWidget(stack, 1);
    outer->addLayout(body, 1);

    auto makePage = [&](QVBoxLayout *&layOut) -> QWidget* {
        QScrollArea *sa = new QScrollArea(&dlg);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        QWidget *w = new QWidget(sa);
        layOut = new QVBoxLayout(w);
        layOut->setContentsMargins(8, 6, 8, 6);
        layOut->setSpacing(8);
        sa->setWidget(w);
        stack->addWidget(sa);
        return w;
    };

    auto addRowSlider = [&](QVBoxLayout *lay, const QString &title, int minV, int maxV, int initV, const QString &suffix) -> QSlider* {
        QHBoxLayout *r = new QHBoxLayout();
        QLabel *l = new QLabel(title, &dlg);
        l->setMinimumWidth(120);
        QSlider *sl = new QSlider(Qt::Horizontal, &dlg);
        sl->setRange(minV, maxV);
        sl->setValue(qBound(minV, initV, maxV));
        QLabel *val = new QLabel(QString::number(sl->value()) + suffix, &dlg);
        val->setMinimumWidth(52);
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(sl, &QSlider::valueChanged, val, [val, suffix](int v) { val->setText(QString::number(v) + suffix); });
        r->addWidget(l);
        r->addWidget(sl, 1);
        r->addWidget(val);
        lay->addLayout(r);
        return sl;
    };

    auto addControlCombo = [&](QVBoxLayout *lay, const QString &title, int initIdx) -> QComboBox* {
        QHBoxLayout *r = new QHBoxLayout();
        QLabel *l = new QLabel(title, &dlg);
        l->setMinimumWidth(120);
        QComboBox *cb = new QComboBox(&dlg);
        cb->addItems({ i18n("Off"), i18n("Pen Pressure"), i18n("Pen Tilt"), i18n("Direction") });
        cb->setCurrentIndex(qBound(0, initIdx, cb->count() - 1));
        r->addWidget(l);
        r->addWidget(cb, 1);
        lay->addLayout(r);
        return cb;
    };

    // 0: Brush Tip Shape
    QVBoxLayout *layTip = nullptr;
    makePage(layTip);
    const int initSize = qBound(1, qRound(settings->paintOpSize()), 1000);
    const int initSpacing = qBound(1, qRound(brushElem.attribute(QStringLiteral("spacing"), QStringLiteral("0.10")).toDouble() * 100.0), 300);
    const int initAngle = qBound(0, qRound(brushElem.attribute(QStringLiteral("angle"), QStringLiteral("0")).toDouble() * 180.0 / 3.14159265), 360);
    const double maskRatio = !maskGen.isNull() ? maskGen.attribute(QStringLiteral("ratio"), QStringLiteral("1.0")).toDouble() : 1.0;
    const double maskFade = !maskGen.isNull() ? maskGen.attribute(QStringLiteral("hfade"), QStringLiteral("1.0")).toDouble() : 1.0;
    QSlider *slTipSize = addRowSlider(layTip, i18n("Size:"), 1, 1000, initSize, QStringLiteral(" px"));
    QHBoxLayout *flipRow = new QHBoxLayout();
    QCheckBox *chkFlipX = new QCheckBox(i18n("Flip X"), &dlg);
    QCheckBox *chkFlipY = new QCheckBox(i18n("Flip Y"), &dlg);
    chkFlipX->setChecked(settings->getBool(QStringLiteral("Mirror/horizontal"), false));
    chkFlipY->setChecked(settings->getBool(QStringLiteral("Mirror/vertical"), false));
    flipRow->addWidget(chkFlipX);
    flipRow->addWidget(chkFlipY);
    flipRow->addStretch();
    layTip->addLayout(flipRow);
    QSlider *slTipAngle = addRowSlider(layTip, i18n("Angle:"), 0, 360, initAngle, QStringLiteral("°"));
    QSlider *slTipRound = addRowSlider(layTip, i18n("Roundness:"), 1, 100, qRound(maskRatio * 100.0), QStringLiteral("%"));
    QSlider *slTipHard = addRowSlider(layTip, i18n("Hardness:"), 0, 100, qRound(maskFade * 100.0), QStringLiteral("%"));
    QSlider *slTipSpacing = addRowSlider(layTip, i18n("Spacing:"), 1, 300, initSpacing, QStringLiteral("%"));
    layTip->addStretch();

    // 1: Shape Dynamics
    QVBoxLayout *layShape = nullptr;
    makePage(layShape);
    QSlider *slSizeJitter = addRowSlider(layShape, i18n("Size Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QComboBox *cbSizeCtrl = addControlCombo(layShape, i18n("Control:"), settings->getBool(QStringLiteral("PressureSize"), false) ? 1 : 0);
    QSlider *slMinDiam = addRowSlider(layShape, i18n("Minimum Diameter:"), 0, 100, 0, QStringLiteral("%"));
    QSlider *slAngleJitter = addRowSlider(layShape, i18n("Angle Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QComboBox *cbAngleCtrl = addControlCombo(layShape, i18n("Angle Control:"), settings->getBool(QStringLiteral("PressureRotation"), false) ? 2 : 0);
    QSlider *slRoundJitter = addRowSlider(layShape, i18n("Roundness Jitter:"), 0, 100, 0, QStringLiteral("%"));
    layShape->addStretch();

    // 2: Scattering
    QVBoxLayout *layScatter = nullptr;
    makePage(layScatter);
    const int initScatter = qBound(0, qRound(settings->getDouble(QStringLiteral("Scatter/strength"), 0.0) * 100.0), 500);
    QSlider *slScatter = addRowSlider(layScatter, i18n("Scatter:"), 0, 500, initScatter, QStringLiteral("%"));
    QCheckBox *chkBothAxes = new QCheckBox(i18n("Both Axes"), &dlg);
    chkBothAxes->setChecked(settings->getBool(QStringLiteral("Scatter/axisX"), true) && settings->getBool(QStringLiteral("Scatter/axisY"), true));
    layScatter->addWidget(chkBothAxes);
    QComboBox *cbScatterCtrl = addControlCombo(layScatter, i18n("Control:"), settings->getBool(QStringLiteral("PressureScatter"), false) ? 1 : 0);
    QSlider *slScatterCount = addRowSlider(layScatter, i18n("Count:"), 1, 16, 1, QString());
    layScatter->addStretch();

    // 3: Texture
    QVBoxLayout *layTex = nullptr;
    makePage(layTex);
    QSlider *slTexScale = addRowSlider(layTex, i18n("Scale:"), 10, 400, qRound(settings->getDouble(QStringLiteral("Texture/Pattern/Scale"), 1.0) * 100.0), QStringLiteral("%"));
    QSlider *slTexBright = addRowSlider(layTex, i18n("Brightness:"), -100, 100, qRound(settings->getDouble(QStringLiteral("Texture/Pattern/Brightness"), 0.0) * 100.0), QString());
    QSlider *slTexContrast = addRowSlider(layTex, i18n("Contrast:"), 0, 200, qRound(settings->getDouble(QStringLiteral("Texture/Pattern/Contrast"), 1.0) * 100.0), QStringLiteral("%"));
    QSlider *slTexDepth = addRowSlider(layTex, i18n("Depth:"), 0, 100, qRound(settings->getDouble(QStringLiteral("Texture/Pattern/Strength"), 1.0) * 100.0), QStringLiteral("%"));
    QCheckBox *chkTexInvert = new QCheckBox(i18n("Invert"), &dlg);
    chkTexInvert->setChecked(settings->getBool(QStringLiteral("Texture/Pattern/Invert"), false));
    layTex->addWidget(chkTexInvert);
    layTex->addStretch();

    // 4: Dual Brush
    QVBoxLayout *layDual = nullptr;
    makePage(layDual);
    QSlider *slDualSize = addRowSlider(layDual, i18n("Dual Size:"), 1, 500, 40, QStringLiteral(" px"));
    QSlider *slDualSpacing = addRowSlider(layDual, i18n("Dual Spacing:"), 1, 200, 25, QStringLiteral("%"));
    QSlider *slDualScatter = addRowSlider(layDual, i18n("Dual Scatter:"), 0, 200, 0, QStringLiteral("%"));
    layDual->addStretch();

    // 5: Color Dynamics
    QVBoxLayout *layColor = nullptr;
    makePage(layColor);
    QSlider *slHueJitter = addRowSlider(layColor, i18n("Hue Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QSlider *slSatJitter = addRowSlider(layColor, i18n("Saturation Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QSlider *slBrightJitter = addRowSlider(layColor, i18n("Brightness Jitter:"), 0, 100, 0, QStringLiteral("%"));
    layColor->addStretch();

    // 6: Transfer
    QVBoxLayout *layTransfer = nullptr;
    makePage(layTransfer);
    QSlider *slOpJitter = addRowSlider(layTransfer, i18n("Opacity Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QComboBox *cbOpCtrl = addControlCombo(layTransfer, i18n("Opacity Control:"), settings->getBool(QStringLiteral("PressureOpacity"), false) ? 1 : 0);
    QSlider *slFlowJitter = addRowSlider(layTransfer, i18n("Flow Jitter:"), 0, 100, 0, QStringLiteral("%"));
    QComboBox *cbFlowCtrl = addControlCombo(layTransfer, i18n("Flow Control:"), settings->getBool(QStringLiteral("PressureFlow"), false) ? 1 : 0);
    layTransfer->addStretch();

    // 7: Options
    QVBoxLayout *layOpts = nullptr;
    makePage(layOpts);
    QCheckBox *chkBuildup = new QCheckBox(i18n("Build-up / Airbrush"), &dlg);
    chkBuildup->setChecked(settings->getBool(QStringLiteral("Airbrush"), false));
    QCheckBox *chkWetEdges = new QCheckBox(i18n("Wet Edges / Softness"), &dlg);
    chkWetEdges->setChecked(settings->getBool(QStringLiteral("PressureSoftness"), false));
    QSlider *slAirRate = addRowSlider(layOpts, i18n("Airbrush Rate:"), 1, 100, qRound(settings->getDouble(QStringLiteral("AirbrushRate"), 20.0)), QString());
    layOpts->addWidget(chkBuildup);
    layOpts->addWidget(chkWetEdges);
    layOpts->addStretch();

    connect(sidebar, &QListWidget::currentRowChanged, stack, &QStackedWidget::setCurrentIndex);

    // Live apply lambda
    auto applyAll = [&]() {
        settings->setPaintOpSize(slTipSize->value());
        settings->setProperty(QStringLiteral("Mirror/horizontal"), chkFlipX->isChecked());
        settings->setProperty(QStringLiteral("Mirror/vertical"), chkFlipY->isChecked());

        if (!brushElem.isNull()) {
            brushElem.setAttribute(QStringLiteral("spacing"), QString::number(slTipSpacing->value() / 100.0, 'f', 3));
            brushElem.setAttribute(QStringLiteral("angle"), QString::number(slTipAngle->value() * 3.14159265 / 180.0, 'f', 4));
            if (!maskGen.isNull()) {
                maskGen.setAttribute(QStringLiteral("ratio"), QString::number(slTipRound->value() / 100.0, 'f', 3));
                const QString hardStr = QString::number(slTipHard->value() / 100.0, 'f', 3);
                maskGen.setAttribute(QStringLiteral("hfade"), hardStr);
                maskGen.setAttribute(QStringLiteral("vfade"), hardStr);
            }
            settings->setProperty(QStringLiteral("brush_definition"), dom.toString());
        }

        const bool shapeOn = (sidebar->item(1)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("PressureSize"), shapeOn && (cbSizeCtrl->currentIndex() > 0 || slSizeJitter->value() > 0));
        settings->setProperty(QStringLiteral("PressureRotation"), shapeOn && (cbAngleCtrl->currentIndex() > 0 || slAngleJitter->value() > 0));
        Q_UNUSED(slMinDiam);
        Q_UNUSED(slRoundJitter);

        const bool scatterOn = (sidebar->item(2)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("PressureScatter"), scatterOn && (slScatter->value() > 0 || cbScatterCtrl->currentIndex() > 0));
        settings->setProperty(QStringLiteral("Scatter/strength"), scatterOn ? (slScatter->value() / 100.0) : 0.0);
        settings->setProperty(QStringLiteral("Scatter/axisX"), chkBothAxes->isChecked());
        settings->setProperty(QStringLiteral("Scatter/axisY"), true);
        Q_UNUSED(slScatterCount);

        const bool texOn = (sidebar->item(3)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("Texture/Pattern/Enabled"), texOn);
        settings->setProperty(QStringLiteral("Texture/Pattern/Scale"), slTexScale->value() / 100.0);
        settings->setProperty(QStringLiteral("Texture/Pattern/Brightness"), slTexBright->value() / 100.0);
        settings->setProperty(QStringLiteral("Texture/Pattern/Contrast"), slTexContrast->value() / 100.0);
        settings->setProperty(QStringLiteral("Texture/Pattern/Strength"), slTexDepth->value() / 100.0);
        settings->setProperty(QStringLiteral("Texture/Pattern/Invert"), chkTexInvert->isChecked());

        const bool dualOn = (sidebar->item(4)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("MaskedBrushEnabled"), dualOn);
        Q_UNUSED(slDualSize);
        Q_UNUSED(slDualSpacing);
        Q_UNUSED(slDualScatter);

        const bool colorOn = (sidebar->item(5)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("PressureHue"), colorOn && slHueJitter->value() > 0);
        settings->setProperty(QStringLiteral("PressureSaturation"), colorOn && slSatJitter->value() > 0);
        settings->setProperty(QStringLiteral("PressureValue"), colorOn && slBrightJitter->value() > 0);

        const bool transferOn = (sidebar->item(6)->checkState() == Qt::Checked);
        settings->setProperty(QStringLiteral("PressureOpacity"), transferOn && (cbOpCtrl->currentIndex() > 0 || slOpJitter->value() > 0));
        settings->setProperty(QStringLiteral("PressureFlow"), transferOn && (cbFlowCtrl->currentIndex() > 0 || slFlowJitter->value() > 0));

        settings->setProperty(QStringLiteral("Airbrush"), chkBuildup->isChecked());
        settings->setProperty(QStringLiteral("AirbrushRate"), slAirRate->value());
        settings->setProperty(QStringLiteral("PressureSoftness"), chkWetEdges->isChecked());

        preset->setDirty(true);
        syncQuickBrushControls();
    };

    // Bottom action bar: Apply Live, Duplicate Preset, Save Brush, Close
    QHBoxLayout *footer = new QHBoxLayout();
    QPushButton *btnApply = new QPushButton(i18n("Apply to Brush"), &dlg);
    QPushButton *btnDup = new QPushButton(i18n("New Brush Preset..."), &dlg);
    QPushButton *btnSave = new QPushButton(i18n("Save Overwrite"), &dlg);
    QPushButton *btnClose = new QPushButton(i18n("Done"), &dlg);
    footer->addWidget(btnApply);
    footer->addWidget(btnDup);
    footer->addWidget(btnSave);
    footer->addStretch();
    footer->addWidget(btnClose);
    outer->addLayout(footer);

    connect(btnApply, &QPushButton::clicked, &dlg, [&]() { applyAll(); });
    connect(btnDup, &QPushButton::clicked, &dlg, [&]() { applyAll(); slotDuplicateActivePreset(); });
    connect(btnSave, &QPushButton::clicked, &dlg, [&]() { applyAll(); slotSaveActivePreset(); });
    connect(btnClose, &QPushButton::clicked, &dlg, [&]() { applyAll(); dlg.accept(); });

    dlg.exec();
}
