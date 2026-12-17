/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "genga_filter.h"

#include <algorithm>
#include <cmath>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QVBoxLayout>

#include <klocalizedstring.h>
#include <kpluginfactory.h>

#include <KoColorSpace.h>
#include <KoColorSpaceMaths.h>
#include <KoColorSpaceRegistry.h>
#include <filter/kis_filter_category_ids.h>
#include <filter/kis_filter_configuration.h>
#include <filter/kis_filter_registry.h>
#include <KisGlobalResourcesInterface.h>

K_PLUGIN_FACTORY_WITH_JSON(GengaFilterFactory, "kritagengafilter.json", registerPlugin<GengaFilterPlugin>();)

namespace {

GengaParams readParams(const KisFilterConfigurationSP config)
{
    GengaParams p;
    if (!config) {
        return p;
    }
    p.outputMode = config->getInt(QStringLiteral("outputMode"), 0);
    p.paperThreshold = qBound(50, config->getInt(QStringLiteral("paperThreshold"), 90), 100);
    p.lineStrength = qBound(0, config->getInt(QStringLiteral("lineStrength"), 35), 100);
    p.colorSensitivity = qBound(5, config->getInt(QStringLiteral("colorSensitivity"), 18), 60);
    p.paperToAlpha = config->getBool(QStringLiteral("paperToAlpha"), true);
    p.tintPureDouga = config->getBool(QStringLiteral("tintPureDouga"), false);
    p.keepBlack = config->getBool(QStringLiteral("keepBlack"), true);
    p.keepRed = config->getBool(QStringLiteral("keepRed"), true);
    p.keepBlue = config->getBool(QStringLiteral("keepBlue"), true);
    p.keepGreen = config->getBool(QStringLiteral("keepGreen"), true);
    p.keepYellow = config->getBool(QStringLiteral("keepYellow"), true);
    return p;
}

enum LineClass {
    ClassBlack = 0,
    ClassRed = 1,
    ClassBlue = 2,
    ClassGreen = 3,
    ClassYellow = 4
};

inline LineClass classifyHue(float hueDeg)
{
    // Standard anime genga/douga pencil hue sectors:
    // Red: 330..360 or 0..35, Yellow: 35..80, Green: 80..175, Blue: 175..330
    if (hueDeg < 35.0f || hueDeg >= 330.0f) {
        return ClassRed;
    }
    if (hueDeg < 80.0f) {
        return ClassYellow;
    }
    if (hueDeg < 175.0f) {
        return ClassGreen;
    }
    return ClassBlue;
}

} // namespace

GengaFilterPlugin::GengaFilterPlugin(QObject *parent, const QVariantList &)
    : QObject(parent)
{
    KisFilterRegistry::instance()->add(KisFilterSP(new KisFilterGenga()));
}

GengaFilterPlugin::~GengaFilterPlugin() = default;

KisFilterGenga::KisFilterGenga()
    : KisColorTransformationFilter(id(), FiltersCategoryArtisticId, i18n("&Genga (Anime Line Extraction)..."))
{
    setColorSpaceIndependence(FULLY_INDEPENDENT);
    setSupportsPainting(true);
    setSupportsAdjustmentLayers(true);
    setSupportsThreading(true);
    setSupportsLevelOfDetail(true);
    setShowConfigurationWidget(true);
}

KoColorTransformation *KisFilterGenga::createTransformation(const KoColorSpace *cs,
                                                            const KisFilterConfigurationSP config) const
{
    return new KisGengaColorTransformation(readParams(config), cs);
}

KisConfigWidget *KisFilterGenga::createConfigurationWidget(QWidget *parent,
                                                           const KisPaintDeviceSP dev,
                                                           bool useForMasks) const
{
    Q_UNUSED(dev);
    Q_UNUSED(useForMasks);
    return new KisGengaConfigWidget(parent);
}

KisFilterConfigurationSP KisFilterGenga::defaultConfiguration(KisResourcesInterfaceSP resourcesInterface) const
{
    KisFilterConfigurationSP config = factoryConfiguration(resourcesInterface);
    config->setProperty(QStringLiteral("outputMode"), 0);
    config->setProperty(QStringLiteral("paperThreshold"), 90);
    config->setProperty(QStringLiteral("lineStrength"), 35);
    config->setProperty(QStringLiteral("colorSensitivity"), 18);
    config->setProperty(QStringLiteral("paperToAlpha"), true);
    config->setProperty(QStringLiteral("tintPureDouga"), false);
    config->setProperty(QStringLiteral("keepBlack"), true);
    config->setProperty(QStringLiteral("keepRed"), true);
    config->setProperty(QStringLiteral("keepBlue"), true);
    config->setProperty(QStringLiteral("keepGreen"), true);
    config->setProperty(QStringLiteral("keepYellow"), true);
    return config;
}

KisGengaColorTransformation::KisGengaColorTransformation(const GengaParams &params, const KoColorSpace *cs)
    : m_params(params)
    , m_colorSpace(cs)
    , m_psize(cs ? cs->pixelSize() : 0)
{
    const KoColorSpace *rgb16 = KoColorSpaceRegistry::instance()->rgb16(QStringLiteral("sRGB-elle-V2-srgbtrc.icc"));
    m_fromConversion = KoColorSpaceRegistry::instance()->createColorConverter(
        m_colorSpace,
        rgb16,
        KoColorConversionTransformation::internalRenderingIntent(),
        KoColorConversionTransformation::internalConversionFlags());
    m_toConversion = KoColorSpaceRegistry::instance()->createColorConverter(
        rgb16,
        m_colorSpace,
        KoColorConversionTransformation::internalRenderingIntent(),
        KoColorConversionTransformation::internalConversionFlags());
}

KisGengaColorTransformation::~KisGengaColorTransformation()
{
    delete m_fromConversion;
    delete m_toConversion;
}

void KisGengaColorTransformation::transform(const quint8 *src, quint8 *dst, qint32 nPixels) const
{
    if (!m_fromConversion || !m_toConversion || m_psize == 0) {
        return;
    }

    constexpr float kInvMax = 1.0f / 65535.0f;
    const float paperCut = m_params.paperThreshold / 100.0f;
    const float chromaMin = m_params.colorSensitivity / 100.0f;
    const float strengthGamma = 1.0f + (m_params.lineStrength / 100.0f) * 2.5f;

    quint16 rgba[4];

    while (nPixels--) {
        // Note: Krita's rgb16 channel order is B, G, R, A in memory
        m_fromConversion->transform(src, reinterpret_cast<quint8 *>(rgba), 1);

        const float b = rgba[0] * kInvMax;
        const float g = rgba[1] * kInvMax;
        const float r = rgba[2] * kInvMax;
        const float a = rgba[3] * kInvMax;

        const float maxC = std::max({r, g, b});
        const float minC = std::min({r, g, b});
        const float chroma = maxC - minC;
        const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;

        // Ink density: how far below paper-white the pixel is (0 = paper, 1 = solid ink)
        float ink = 0.0f;
        if (paperCut > 0.001f) {
            const float darkness = 1.0f - (minC / paperCut);
            const float lumaInk = 1.0f - (luma / paperCut);
            ink = std::clamp(std::max(darkness, lumaInk), 0.0f, 1.0f);
        }

        // Apply line strength curve for crisp anti-aliased linework
        if (ink > 0.0f) {
            ink = 1.0f - std::pow(1.0f - ink, strengthGamma);
        }

        // Classify pixel into Black or Red/Blue/Green/Yellow genga guide line
        LineClass lineClass = ClassBlack;
        if (chroma >= chromaMin) {
            float hue = 0.0f;
            if (maxC == r) {
                hue = 60.0f * std::fmod(((g - b) / chroma) + 6.0f, 6.0f);
            } else if (maxC == g) {
                hue = 60.0f * (((b - r) / chroma) + 2.0f);
            } else {
                hue = 60.0f * (((r - g) / chroma) + 4.0f);
            }
            lineClass = classifyHue(hue);
        }

        bool keep = false;
        switch (m_params.outputMode) {
        case 1: keep = (lineClass == ClassBlack); break;
        case 2: keep = (lineClass == ClassRed); break;
        case 3: keep = (lineClass == ClassBlue); break;
        case 4: keep = (lineClass == ClassGreen); break;
        case 5: keep = (lineClass == ClassYellow); break;
        default:
            switch (lineClass) {
            case ClassBlack:  keep = m_params.keepBlack; break;
            case ClassRed:    keep = m_params.keepRed; break;
            case ClassBlue:   keep = m_params.keepBlue; break;
            case ClassGreen:  keep = m_params.keepGreen; break;
            case ClassYellow: keep = m_params.keepYellow; break;
            }
            break;
        }

        if (!keep) {
            ink = 0.0f;
        }

        float outR = r;
        float outG = g;
        float outB = b;
        float outA = a;

        if (ink <= 0.0005f) {
            if (m_params.paperToAlpha) {
                outR = outG = outB = 0.0f;
                outA = 0.0f;
            } else {
                outR = outG = outB = 1.0f;
                outA = a;
            }
        } else {
            if (m_params.tintPureDouga) {
                switch (lineClass) {
                case ClassBlack:  outR = 0.0f;  outG = 0.0f;  outB = 0.0f;  break;
                case ClassRed:    outR = 0.90f; outG = 0.10f; outB = 0.10f; break;
                case ClassBlue:   outR = 0.10f; outG = 0.30f; outB = 0.90f; break;
                case ClassGreen:  outR = 0.10f; outG = 0.70f; outB = 0.20f; break;
                case ClassYellow: outR = 0.90f; outG = 0.72f; outB = 0.0f;  break;
                }
            } else {
                // Un-premultiply paper white out of the stroke color so anti-aliased edges stay clean
                const float invInk = 1.0f / std::max(ink, 0.05f);
                outR = std::clamp(1.0f - (1.0f - r) * invInk, 0.0f, 1.0f);
                outG = std::clamp(1.0f - (1.0f - g) * invInk, 0.0f, 1.0f);
                outB = std::clamp(1.0f - (1.0f - b) * invInk, 0.0f, 1.0f);
            }

            if (m_params.paperToAlpha) {
                outA = std::clamp(a * ink, 0.0f, 1.0f);
            } else {
                // Blend line over pure white paper
                outR = outR * ink + (1.0f - ink);
                outG = outG * ink + (1.0f - ink);
                outB = outB * ink + (1.0f - ink);
                outA = a;
            }
        }

        rgba[0] = static_cast<quint16>(std::clamp(outB * 65535.0f, 0.0f, 65535.0f));
        rgba[1] = static_cast<quint16>(std::clamp(outG * 65535.0f, 0.0f, 65535.0f));
        rgba[2] = static_cast<quint16>(std::clamp(outR * 65535.0f, 0.0f, 65535.0f));
        rgba[3] = static_cast<quint16>(std::clamp(outA * 65535.0f, 0.0f, 65535.0f));

        m_toConversion->transform(reinterpret_cast<quint8 *>(rgba), dst, 1);
        src += m_psize;
        dst += m_psize;
    }
}

KisGengaConfigWidget::KisGengaConfigWidget(QWidget *parent)
    : KisConfigWidget(parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(6);

    QFormLayout *form = new QFormLayout();

    m_cmbOutputMode = new QComboBox(this);
    m_cmbOutputMode->addItems({
        i18n("Full Genga (All Selected Lines)"),
        i18n("Black Lineart Only"),
        i18n("Red Shadow Guide Only"),
        i18n("Blue Shadow/Highlight Guide Only"),
        i18n("Green Guide Only"),
        i18n("Yellow Highlight Guide Only")
    });
    form->addRow(i18n("Output Mode:"), m_cmbOutputMode);

    auto makeSliderRow = [&](int minV, int maxV, int defV, QSlider *&sliderOut, QLabel *&lblOut) {
        QWidget *row = new QWidget(this);
        QHBoxLayout *hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        sliderOut = new QSlider(Qt::Horizontal, row);
        sliderOut->setRange(minV, maxV);
        sliderOut->setValue(defV);
        lblOut = new QLabel(QString::number(defV) + QLatin1Char('%'), row);
        lblOut->setMinimumWidth(38);
        hl->addWidget(sliderOut, 1);
        hl->addWidget(lblOut);
        connect(sliderOut, &QSlider::valueChanged, this, [this, lblOut](int v) {
            lblOut->setText(QString::number(v) + QLatin1Char('%'));
            emit sigConfigurationItemChanged();
        });
        return row;
    };

    form->addRow(i18n("Paper Threshold:"), makeSliderRow(50, 100, 90, m_sliderPaper, m_lblPaper));
    form->addRow(i18n("Line Strength:"), makeSliderRow(0, 100, 35, m_sliderStrength, m_lblStrength));
    form->addRow(i18n("Color Sensitivity:"), makeSliderRow(5, 60, 18, m_sliderChroma, m_lblChroma));
    root->addLayout(form);

    m_chkPaperToAlpha = new QCheckBox(i18n("Paper White to Transparent (Alpha)"), this);
    m_chkPaperToAlpha->setChecked(true);
    m_chkTintPure = new QCheckBox(i18n("Snap Lines to Pure Douga Colors"), this);
    m_chkTintPure->setChecked(false);
    root->addWidget(m_chkPaperToAlpha);
    root->addWidget(m_chkTintPure);

    QGridLayout *channels = new QGridLayout();
    m_chkBlack = new QCheckBox(i18n("Black"), this);
    m_chkRed = new QCheckBox(i18n("Red"), this);
    m_chkBlue = new QCheckBox(i18n("Blue"), this);
    m_chkGreen = new QCheckBox(i18n("Green"), this);
    m_chkYellow = new QCheckBox(i18n("Yellow"), this);
    m_chkBlack->setChecked(true);
    m_chkRed->setChecked(true);
    m_chkBlue->setChecked(true);
    m_chkGreen->setChecked(true);
    m_chkYellow->setChecked(true);
    channels->addWidget(m_chkBlack, 0, 0);
    channels->addWidget(m_chkRed, 0, 1);
    channels->addWidget(m_chkBlue, 0, 2);
    channels->addWidget(m_chkGreen, 1, 0);
    channels->addWidget(m_chkYellow, 1, 1);
    root->addLayout(channels);
    root->addStretch(1);

    connect(m_cmbOutputMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkPaperToAlpha, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkTintPure, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkBlack, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkRed, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkBlue, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkGreen, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
    connect(m_chkYellow, &QCheckBox::toggled, this, &KisConfigWidget::sigConfigurationItemChanged);
}

KisPropertiesConfigurationSP KisGengaConfigWidget::configuration() const
{
    KisFilterConfigurationSP cfg = new KisFilterConfiguration(
        KisFilterGenga::id().id(), 1, KisGlobalResourcesInterface::instance());
    cfg->setProperty(QStringLiteral("outputMode"), m_cmbOutputMode->currentIndex());
    cfg->setProperty(QStringLiteral("paperThreshold"), m_sliderPaper->value());
    cfg->setProperty(QStringLiteral("lineStrength"), m_sliderStrength->value());
    cfg->setProperty(QStringLiteral("colorSensitivity"), m_sliderChroma->value());
    cfg->setProperty(QStringLiteral("paperToAlpha"), m_chkPaperToAlpha->isChecked());
    cfg->setProperty(QStringLiteral("tintPureDouga"), m_chkTintPure->isChecked());
    cfg->setProperty(QStringLiteral("keepBlack"), m_chkBlack->isChecked());
    cfg->setProperty(QStringLiteral("keepRed"), m_chkRed->isChecked());
    cfg->setProperty(QStringLiteral("keepBlue"), m_chkBlue->isChecked());
    cfg->setProperty(QStringLiteral("keepGreen"), m_chkGreen->isChecked());
    cfg->setProperty(QStringLiteral("keepYellow"), m_chkYellow->isChecked());
    return cfg;
}

void KisGengaConfigWidget::setConfiguration(const KisPropertiesConfigurationSP config)
{
    if (!config) {
        return;
    }
    const QSignalBlocker b0(m_cmbOutputMode);
    const QSignalBlocker b1(m_sliderPaper);
    const QSignalBlocker b2(m_sliderStrength);
    const QSignalBlocker b3(m_sliderChroma);
    const QSignalBlocker b4(m_chkPaperToAlpha);
    const QSignalBlocker b5(m_chkTintPure);
    const QSignalBlocker b6(m_chkBlack);
    const QSignalBlocker b7(m_chkRed);
    const QSignalBlocker b8(m_chkBlue);
    const QSignalBlocker b9(m_chkGreen);
    const QSignalBlocker b10(m_chkYellow);

    m_cmbOutputMode->setCurrentIndex(config->getInt(QStringLiteral("outputMode"), 0));
    const int paper = qBound(50, config->getInt(QStringLiteral("paperThreshold"), 90), 100);
    const int strength = qBound(0, config->getInt(QStringLiteral("lineStrength"), 35), 100);
    const int chroma = qBound(5, config->getInt(QStringLiteral("colorSensitivity"), 18), 60);
    m_sliderPaper->setValue(paper);
    m_lblPaper->setText(QString::number(paper) + QLatin1Char('%'));
    m_sliderStrength->setValue(strength);
    m_lblStrength->setText(QString::number(strength) + QLatin1Char('%'));
    m_sliderChroma->setValue(chroma);
    m_lblChroma->setText(QString::number(chroma) + QLatin1Char('%'));

    m_chkPaperToAlpha->setChecked(config->getBool(QStringLiteral("paperToAlpha"), true));
    m_chkTintPure->setChecked(config->getBool(QStringLiteral("tintPureDouga"), false));
    m_chkBlack->setChecked(config->getBool(QStringLiteral("keepBlack"), true));
    m_chkRed->setChecked(config->getBool(QStringLiteral("keepRed"), true));
    m_chkBlue->setChecked(config->getBool(QStringLiteral("keepBlue"), true));
    m_chkGreen->setChecked(config->getBool(QStringLiteral("keepGreen"), true));
    m_chkYellow->setChecked(config->getBool(QStringLiteral("keepYellow"), true));
}

#include "genga_filter.moc"
