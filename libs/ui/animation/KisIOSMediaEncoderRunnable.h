/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef KISIOSMEDIAENCODERRUNNABLE_H
#define KISIOSMEDIAENCODERRUNNABLE_H

#include "KisMediaEncoderWrapper.h"
#include <QWidget>

class QSpinBox;

class KisIOSMediaEncoderRunnable : public KisMediaEncoderRunnable
{
public:
    static KisIOSMediaEncoderRunnable *create(const KisMediaEncoderWrapperSettings &settings,
                                              QObject *parent = nullptr);

    static void getSupportedFormats(QVector<KisMediaEncoderFormat *> &outSupportedFormats);

protected:
    KisIOSMediaEncoderRunnable(const KisMediaEncoderWrapperSettings &settings, QObject *parent);

    EncodeResult encode(QString &outErrorMessage) override;

private:
    static constexpr int FORMAT_MP4_H264 = 0;
    static constexpr int FORMAT_MOV_HEVC = 1;
    static constexpr int FORMAT_MOV_PRORES4444 = 2;

    class Format;

    EncodeResult encodeVideoAndAudio(const Format *format, QString &outErrorMessage);
};

class KisIOSMediaEncoderPreferencesWidget : public QWidget
{
    Q_OBJECT
public:
    explicit KisIOSMediaEncoderPreferencesWidget(bool configurableBitrate, QWidget *parent = nullptr);

    int videoBitrateKbps() const;
    void setVideoBitrateKbps(int kbps);

private:
    QSpinBox *m_intVideoBitrate {nullptr};
};

#endif // KISIOSMEDIAENCODERRUNNABLE_H
