/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KRITA_GENGA_FILTER_H
#define KRITA_GENGA_FILTER_H

#include <QObject>
#include <QVariant>

#include <KoColorTransformation.h>
#include <filter/kis_color_transformation_filter.h>
#include <kis_config_widget.h>

class QCheckBox;
class QComboBox;
class QLabel;
class QSlider;
class KoColorConversionTransformation;
class KoColorSpace;

struct GengaParams {
    int outputMode {0};        // 0=Full, 1=Black, 2=Red, 3=Blue, 4=Green, 5=Yellow
    int paperThreshold {90};   // 50..100 (%)
    int lineStrength {35};     // 0..100 (%)
    int colorSensitivity {18}; // 5..60 (%)
    bool paperToAlpha {true};
    bool tintPureDouga {false};
    bool keepBlack {true};
    bool keepRed {true};
    bool keepBlue {true};
    bool keepGreen {true};
    bool keepYellow {true};
};

class GengaFilterPlugin : public QObject
{
    Q_OBJECT
public:
    GengaFilterPlugin(QObject *parent, const QVariantList &);
    ~GengaFilterPlugin() override;
};

class KisGengaColorTransformation : public KoColorTransformation
{
public:
    KisGengaColorTransformation(const GengaParams &params, const KoColorSpace *cs);
    ~KisGengaColorTransformation() override;

    void transform(const quint8 *src, quint8 *dst, qint32 nPixels) const override;

private:
    GengaParams m_params;
    const KoColorSpace *m_colorSpace {nullptr};
    quint32 m_psize {0};
    KoColorConversionTransformation *m_fromConversion {nullptr};
    KoColorConversionTransformation *m_toConversion {nullptr};
};

class KisGengaConfigWidget : public KisConfigWidget
{
    Q_OBJECT
public:
    explicit KisGengaConfigWidget(QWidget *parent = nullptr);
    ~KisGengaConfigWidget() override = default;

    KisPropertiesConfigurationSP configuration() const override;
    void setConfiguration(const KisPropertiesConfigurationSP config) override;

private:
    QComboBox *m_cmbOutputMode {nullptr};
    QSlider *m_sliderPaper {nullptr};
    QLabel *m_lblPaper {nullptr};
    QSlider *m_sliderStrength {nullptr};
    QLabel *m_lblStrength {nullptr};
    QSlider *m_sliderChroma {nullptr};
    QLabel *m_lblChroma {nullptr};
    QCheckBox *m_chkPaperToAlpha {nullptr};
    QCheckBox *m_chkTintPure {nullptr};
    QCheckBox *m_chkBlack {nullptr};
    QCheckBox *m_chkRed {nullptr};
    QCheckBox *m_chkBlue {nullptr};
    QCheckBox *m_chkGreen {nullptr};
    QCheckBox *m_chkYellow {nullptr};
};

class KisFilterGenga : public KisColorTransformationFilter
{
public:
    KisFilterGenga();

    static inline KoID id() {
        return KoID(QStringLiteral("genga"), i18n("Genga (Anime Line Extraction)"));
    }

    KoColorTransformation *createTransformation(const KoColorSpace *cs,
                                                const KisFilterConfigurationSP config) const override;
    KisConfigWidget *createConfigurationWidget(QWidget *parent,
                                               const KisPaintDeviceSP dev,
                                               bool useForMasks) const override;
    KisFilterConfigurationSP defaultConfiguration(KisResourcesInterfaceSP resourcesInterface) const override;
};

#endif // KRITA_GENGA_FILTER_H
