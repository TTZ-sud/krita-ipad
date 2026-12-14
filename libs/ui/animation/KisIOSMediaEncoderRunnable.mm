/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "KisIOSMediaEncoderRunnable.h"

#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QImage>
#include <QLabel>
#include <QSpinBox>
#include <QThread>

#include <klocalizedstring.h>
#include <kis_assert.h>
#include <kis_debug.h>

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

namespace
{
constexpr int DEFAULT_VIDEO_BITRATE_KBPS = 12000;
} // namespace

class KisIOSMediaEncoderRunnable::Format : public KisMediaEncoderFormat
{
public:
    explicit Format(int formatId)
        : KisMediaEncoderFormat()
        , m_formatId(formatId)
    {
    }

    int formatId() const
    {
        return m_formatId;
    }

    Type type() const override
    {
        return Type::IOSMediaEncoder;
    }

    QString key() const override
    {
        switch (m_formatId) {
        case FORMAT_MP4_H264:
            return QStringLiteral("ios:mp4:h264");
        case FORMAT_MOV_HEVC:
            return QStringLiteral("ios:mov:hevc");
        case FORMAT_MOV_PRORES4444:
            return QStringLiteral("ios:mov:prores4444");
        default:
            return QStringLiteral("ios:unknown");
        }
    }

    QString title() const override
    {
        switch (m_formatId) {
        case FORMAT_MP4_H264:
            return i18n("MPEG-4 Video (H.264)");
        case FORMAT_MOV_HEVC:
            return i18n("QuickTime Video (HEVC / H.265)");
        case FORMAT_MOV_PRORES4444:
            return i18n("Apple ProRes 4444 (Lossless Alpha)");
        default:
            return i18n("Unknown Video Format");
        }
    }

    QString extension() const override
    {
        switch (m_formatId) {
        case FORMAT_MP4_H264:
            return QStringLiteral("mp4");
        case FORMAT_MOV_HEVC:
        case FORMAT_MOV_PRORES4444:
        default:
            return QStringLiteral("mov");
        }
    }

    bool supportsAudio() const override
    {
        return true;
    }

    bool hasConfigurableBitrate() const
    {
        return m_formatId != FORMAT_MOV_PRORES4444;
    }

    QWidget *createPreferencesWidget(const QVariantMap &preferences) const override
    {
        if (!hasConfigurableBitrate()) {
            return nullptr;
        }
        KisIOSMediaEncoderPreferencesWidget *pw = new KisIOSMediaEncoderPreferencesWidget(true);
        applyPreferencesToWidget(pw, preferences);
        return pw;
    }

    void resetPreferencesWidget(QWidget *widget) const override
    {
        KisIOSMediaEncoderPreferencesWidget *pw = qobject_cast<KisIOSMediaEncoderPreferencesWidget *>(widget);
        if (pw) {
            applyPreferencesToWidget(pw, QVariantMap());
        }
    }

    QVariantMap getPreferencesFromWidget(QWidget *widget) const override
    {
        QVariantMap prefs;
        KisIOSMediaEncoderPreferencesWidget *pw = qobject_cast<KisIOSMediaEncoderPreferencesWidget *>(widget);
        if (pw) {
            prefs.insert(QStringLiteral("videoBitrateKbps"), pw->videoBitrateKbps());
        }
        return prefs;
    }

    int resolveBitrateBps(const QVariantMap &preferences) const
    {
        int kbps = preferences.value(QStringLiteral("videoBitrateKbps"), DEFAULT_VIDEO_BITRATE_KBPS).toInt();
        if (kbps < 500) {
            kbps = 500;
        }
        return kbps * 1000;
    }

private:
    void applyPreferencesToWidget(KisIOSMediaEncoderPreferencesWidget *pw, const QVariantMap &preferences) const
    {
        int kbps = preferences.value(QStringLiteral("videoBitrateKbps"), DEFAULT_VIDEO_BITRATE_KBPS).toInt();
        pw->setVideoBitrateKbps(kbps);
    }

    int m_formatId;
};

KisIOSMediaEncoderPreferencesWidget::KisIOSMediaEncoderPreferencesWidget(bool configurableBitrate, QWidget *parent)
    : QWidget(parent)
{
    QFormLayout *form = new QFormLayout(this);
    if (configurableBitrate) {
        m_intVideoBitrate = new QSpinBox(this);
        m_intVideoBitrate->setRange(500, 200000);
        m_intVideoBitrate->setSingleStep(1000);
        m_intVideoBitrate->setSuffix(QStringLiteral(" kbps"));
        m_intVideoBitrate->setValue(DEFAULT_VIDEO_BITRATE_KBPS);
        form->addRow(i18n("Video bitrate:"), m_intVideoBitrate);
    }
}

int KisIOSMediaEncoderPreferencesWidget::videoBitrateKbps() const
{
    return m_intVideoBitrate ? m_intVideoBitrate->value() : DEFAULT_VIDEO_BITRATE_KBPS;
}

void KisIOSMediaEncoderPreferencesWidget::setVideoBitrateKbps(int kbps)
{
    if (m_intVideoBitrate) {
        m_intVideoBitrate->setValue(kbps);
    }
}

KisIOSMediaEncoderRunnable *KisIOSMediaEncoderRunnable::create(const KisMediaEncoderWrapperSettings &settings,
                                                               QObject *parent)
{
    if (settings.format && settings.format->type() == KisMediaEncoderFormat::Type::IOSMediaEncoder) {
        return new KisIOSMediaEncoderRunnable(settings, parent);
    }
    return nullptr;
}

void KisIOSMediaEncoderRunnable::getSupportedFormats(QVector<KisMediaEncoderFormat *> &outSupportedFormats)
{
    outSupportedFormats.append(new Format(FORMAT_MP4_H264));
    outSupportedFormats.append(new Format(FORMAT_MOV_HEVC));
    if (@available(iOS 15.0, *)) {
        outSupportedFormats.append(new Format(FORMAT_MOV_PRORES4444));
    }
}

KisIOSMediaEncoderRunnable::KisIOSMediaEncoderRunnable(const KisMediaEncoderWrapperSettings &settings, QObject *parent)
    : KisMediaEncoderRunnable(settings, parent)
{
}

KisMediaEncoderRunnable::EncodeResult KisIOSMediaEncoderRunnable::encode(QString &outErrorMessage)
{
    const Format *format = dynamic_cast<const Format *>(settings().format);
    if (!format) {
        outErrorMessage = i18n("Invalid iOS media encoder format");
        return EncodeResult::Failed;
    }

    @autoreleasepool {
        return encodeVideoAndAudio(format, outErrorMessage);
    }
}

KisMediaEncoderRunnable::EncodeResult KisIOSMediaEncoderRunnable::encodeVideoAndAudio(const Format *format,
                                                                                      QString &outErrorMessage)
{
    const KisMediaEncoderWrapperSettings cfg = settings();
    const int outWidth = qMax(2, cfg.outputSize.width());
    const int outHeight = qMax(2, cfg.outputSize.height());
    const int fps = qMax(1, cfg.outputFps);

    // AVAssetWriter fails if the target output file already exists on disk.
    if (QFile::exists(cfg.outputFile)) {
        if (!QFile::remove(cfg.outputFile)) {
            outErrorMessage = i18n("Could not overwrite existing video file: %1", cfg.outputFile);
            return EncodeResult::Failed;
        }
    }

    NSString *nsOutputPath = cfg.outputFile.toNSString();
    NSURL *outputURL = [NSURL fileURLWithPath:nsOutputPath];

    AVFileType fileType = (format->formatId() == FORMAT_MP4_H264) ? AVFileTypeMPEG4 : AVFileTypeQuickTimeMovie;

    NSError *writerError = nil;
    AVAssetWriter *assetWriter = [[AVAssetWriter alloc] initWithURL:outputURL fileType:fileType error:&writerError];
    if (!assetWriter || writerError) {
        QString errDesc = writerError ? QString::fromNSString([writerError localizedDescription]) : QStringLiteral("Unknown error");
        outErrorMessage = i18n("Failed to initialize AVAssetWriter: %1", errDesc);
        return EncodeResult::Failed;
    }

    AVVideoCodecType codecType = AVVideoCodecTypeH264;
    if (format->formatId() == FORMAT_MOV_HEVC) {
        codecType = AVVideoCodecTypeHEVC;
    } else if (format->formatId() == FORMAT_MOV_PRORES4444) {
        if (@available(iOS 11.0, *)) {
            codecType = AVVideoCodecTypeAppleProRes4444;
        }
    }

    NSMutableDictionary *videoSettings = [NSMutableDictionary dictionaryWithObjectsAndKeys:
        codecType, AVVideoCodecKey,
        @(outWidth), AVVideoWidthKey,
        @(outHeight), AVVideoHeightKey,
        nil];

    if (format->hasConfigurableBitrate()) {
        int bitrateBps = format->resolveBitrateBps(cfg.formatPreferences);
        NSDictionary *compressionProps = @{
            AVVideoAverageBitRateKey : @(bitrateBps),
            AVVideoExpectedSourceFrameRateKey : @(fps),
        };
        videoSettings[AVVideoCompressionPropertiesKey] = compressionProps;
    }

    if (![assetWriter canApplyOutputSettings:videoSettings forMediaType:AVMediaTypeVideo]) {
        // Fallback if hardware encoder rejects ProRes 4444 on older A-series chips
        if (format->formatId() == FORMAT_MOV_PRORES4444) {
            outErrorMessage = i18n("This iPad hardware does not support Apple ProRes 4444 encoding. Please choose H.264 or HEVC.");
        } else {
            outErrorMessage = i18n("Selected video codec and resolution (%1x%2) are not supported by hardware encoder.",
                                   outWidth,
                                   outHeight);
        }
        return EncodeResult::Failed;
    }

    AVAssetWriterInput *videoInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                                        outputSettings:videoSettings];
    videoInput.expectsMediaDataInRealTime = NO;

    NSDictionary *pixelBufferAttributes = @{
        (NSString *)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
        (NSString *)kCVPixelBufferWidthKey : @(outWidth),
        (NSString *)kCVPixelBufferHeightKey : @(outHeight),
        (NSString *)kCVPixelBufferCGImageCompatibilityKey : @YES,
        (NSString *)kCVPixelBufferCGBitmapContextCompatibilityKey : @YES,
    };

    AVAssetWriterInputPixelBufferAdaptor *adaptor =
        [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:videoInput
                                                                         sourcePixelBufferAttributes:pixelBufferAttributes];

    if (![assetWriter canAddInput:videoInput]) {
        outErrorMessage = i18n("Cannot attach video writer input to AVAssetWriter");
        return EncodeResult::Failed;
    }
    [assetWriter addInput:videoInput];

    // Optional audio track muxing using AVAssetReader -> AVAssetWriterInput
    AVAssetReader *audioReader = nil;
    AVAssetReaderTrackOutput *audioReaderOutput = nil;
    AVAssetWriterInput *audioWriterInput = nil;
    double totalVideoDurationSeconds = double(cfg.inputFiles.size()) / double(qMax(1, cfg.inputFps));

    if (!cfg.audioFile.isEmpty() && QFileInfo::exists(cfg.audioFile)) {
        NSURL *audioURL = [NSURL fileURLWithPath:cfg.audioFile.toNSString()];
        AVURLAsset *audioAsset = [AVURLAsset URLAssetWithURL:audioURL options:nil];
        NSArray<AVAssetTrack *> *audioTracks = [audioAsset tracksWithMediaType:AVMediaTypeAudio];
        if (audioTracks.count > 0) {
            AVAssetTrack *audioTrack = audioTracks.firstObject;
            NSError *readerError = nil;
            audioReader = [[AVAssetReader alloc] initWithAsset:audioAsset error:&readerError];
            if (audioReader && !readerError) {
                const double seekSeconds = double(qMax(0, cfg.audioSeekFrame)) / double(qMax(1, cfg.inputFps));
                CMTime startAudioTime = CMTimeMakeWithSeconds(seekSeconds, 44100);
                CMTime durationAudioTime = CMTimeMakeWithSeconds(totalVideoDurationSeconds, 44100);
                audioReader.timeRange = CMTimeRangeMake(startAudioTime, durationAudioTime);

                NSDictionary *pcmReadSettings = @{
                    AVFormatIDKey : @(kAudioFormatLinearPCM),
                    AVLinearPCMBitDepthKey : @(16),
                    AVLinearPCMIsBigEndianKey : @NO,
                    AVLinearPCMIsFloatKey : @NO,
                    AVLinearPCMIsNonInterleaved : @NO,
                };
                audioReaderOutput = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:audioTrack
                                                                               outputSettings:pcmReadSettings];
                if ([audioReader canAddOutput:audioReaderOutput]) {
                    [audioReader addOutput:audioReaderOutput];

                    AudioChannelLayout acl;
                    memset(&acl, 0, sizeof(acl));
                    acl.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;

                    NSDictionary *aacWriteSettings = @{
                        AVFormatIDKey : @(kAudioFormatMPEG4AAC),
                        AVSampleRateKey : @(44100),
                        AVNumberOfChannelsKey : @(2),
                        AVEncoderBitRateKey : @(128000),
                        AVChannelLayoutKey : [NSData dataWithBytes:&acl length:sizeof(acl)],
                    };

                    if ([assetWriter canApplyOutputSettings:aacWriteSettings forMediaType:AVMediaTypeAudio]) {
                        audioWriterInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio
                                                                              outputSettings:aacWriteSettings];
                        audioWriterInput.expectsMediaDataInRealTime = NO;
                        if ([assetWriter canAddInput:audioWriterInput]) {
                            [assetWriter addInput:audioWriterInput];
                        } else {
                            audioWriterInput = nil;
                        }
                    }
                }
            }
        }
    }

    if (![assetWriter startWriting]) {
        QString errDesc = assetWriter.error ? QString::fromNSString([assetWriter.error localizedDescription])
                                            : QStringLiteral("Unknown error");
        outErrorMessage = i18n("AVAssetWriter failed to start writing: %1", errDesc);
        return EncodeResult::Failed;
    }

    [assetWriter startSessionAtSourceTime:kCMTimeZero];

    if (audioReader && audioWriterInput) {
        if (![audioReader startReading]) {
            audioWriterInput = nil;
        }
    }

    const Qt::TransformationMode scaleMode =
        (cfg.scaleFilter == QStringLiteral("neighbor")) ? Qt::FastTransformation : Qt::SmoothTransformation;

    int64_t currentFrameIndex = 0;
    Frame frame;
    while (nextFrame(frame)) {
        if (isCancelled()) {
            [assetWriter cancelWriting];
            QFile::remove(cfg.outputFile);
            return EncodeResult::Cancelled;
        }

        @autoreleasepool {
            QImage img;
            if (!frame.readImage(img)) {
                [assetWriter cancelWriting];
                QFile::remove(cfg.outputFile);
                outErrorMessage = i18n("Failed to read rendered animation frame: %1", frame.path());
                return EncodeResult::Failed;
            }

            if (img.width() != outWidth || img.height() != outHeight) {
                img = img.scaled(outWidth, outHeight, Qt::IgnoreAspectRatio, scaleMode);
            }

            // Convert to 32-bit ARGB (little-endian BGRA in memory, matching kCVPixelFormatType_32BGRA)
            if (img.format() != QImage::Format_ARGB32 && img.format() != QImage::Format_ARGB32_Premultiplied) {
                img = img.convertToFormat(format->formatId() == FORMAT_MOV_PRORES4444
                                              ? QImage::Format_ARGB32_Premultiplied
                                              : QImage::Format_RGB32);
            }

            CVPixelBufferPoolRef pool = adaptor.pixelBufferPool;
            if (!pool) {
                [assetWriter cancelWriting];
                QFile::remove(cfg.outputFile);
                outErrorMessage = i18n("AVAssetWriter pixel buffer pool is unavailable");
                return EncodeResult::Failed;
            }

            for (int inst = 0; inst < frame.instances(); ++inst) {
                while (!videoInput.readyForMoreMediaData) {
                    if (isCancelled()) {
                        [assetWriter cancelWriting];
                        QFile::remove(cfg.outputFile);
                        return EncodeResult::Cancelled;
                    }
                    if (assetWriter.status == AVAssetWriterStatusFailed) {
                        QString errDesc = assetWriter.error
                            ? QString::fromNSString([assetWriter.error localizedDescription])
                            : QStringLiteral("Unknown error");
                        outErrorMessage = i18n("Video encoding failed: %1", errDesc);
                        return EncodeResult::Failed;
                    }
                    QThread::msleep(2);
                }

                CVPixelBufferRef pixelBuffer = nullptr;
                CVReturn cvRet = CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pixelBuffer);
                if (cvRet != kCVReturnSuccess || !pixelBuffer) {
                    [assetWriter cancelWriting];
                    QFile::remove(cfg.outputFile);
                    outErrorMessage = i18n("Failed to allocate CVPixelBuffer (status %1)", int(cvRet));
                    return EncodeResult::Failed;
                }

                CVPixelBufferLockBaseAddress(pixelBuffer, 0);
                uint8_t *dstBase = static_cast<uint8_t *>(CVPixelBufferGetBaseAddress(pixelBuffer));
                const size_t dstBytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer);
                const size_t copyBytesPerRow = qMin<size_t>(dstBytesPerRow, size_t(outWidth) * 4);

                for (int y = 0; y < outHeight; ++y) {
                    const uchar *srcLine = img.constScanLine(y);
                    memcpy(dstBase + size_t(y) * dstBytesPerRow, srcLine, copyBytesPerRow);
                }
                CVPixelBufferUnlockBaseAddress(pixelBuffer, 0);

                CMTime presentationTime = CMTimeMake(currentFrameIndex, fps);
                BOOL appended = [adaptor appendPixelBuffer:pixelBuffer withPresentationTime:presentationTime];
                CVPixelBufferRelease(pixelBuffer);

                if (!appended) {
                    QString errDesc = assetWriter.error
                        ? QString::fromNSString([assetWriter.error localizedDescription])
                        : QStringLiteral("Unknown error");
                    [assetWriter cancelWriting];
                    QFile::remove(cfg.outputFile);
                    outErrorMessage = i18n("Failed to append video frame %1: %2", currentFrameIndex, errDesc);
                    return EncodeResult::Failed;
                }

                ++currentFrameIndex;
            }
        }
    }

    [videoInput markAsFinished];

    // Pump audio samples if audio muxing was configured
    if (audioReader && audioReaderOutput && audioWriterInput) {
        const double seekSeconds = double(qMax(0, cfg.audioSeekFrame)) / double(qMax(1, cfg.inputFps));
        const CMTime timeOffset = CMTimeMakeWithSeconds(seekSeconds, 44100);

        while (audioReader.status == AVAssetReaderStatusReading) {
            if (isCancelled()) {
                [audioReader cancelReading];
                [assetWriter cancelWriting];
                QFile::remove(cfg.outputFile);
                return EncodeResult::Cancelled;
            }

            while (!audioWriterInput.readyForMoreMediaData) {
                if (isCancelled() || assetWriter.status == AVAssetWriterStatusFailed) {
                    break;
                }
                QThread::msleep(2);
            }

            CMSampleBufferRef sampleBuffer = [audioReaderOutput copyNextSampleBuffer];
            if (!sampleBuffer) {
                break;
            }

            CMSampleBufferRef adjustedBuffer = nullptr;
            CMItemCount timingCount = 0;
            CMSampleBufferGetSampleTimingInfoArray(sampleBuffer, 0, nullptr, &timingCount);
            if (timingCount > 0 && seekSeconds > 0.0) {
                QVector<CMSampleTimingInfo> timings(timingCount);
                if (CMSampleBufferGetSampleTimingInfoArray(sampleBuffer, timingCount, timings.data(), &timingCount) == noErr) {
                    for (CMItemCount i = 0; i < timingCount; ++i) {
                        if (CMTIME_IS_VALID(timings[i].presentationTimeStamp)) {
                            timings[i].presentationTimeStamp = CMTimeSubtract(timings[i].presentationTimeStamp, timeOffset);
                        }
                        if (CMTIME_IS_VALID(timings[i].decodeTimeStamp)) {
                            timings[i].decodeTimeStamp = CMTimeSubtract(timings[i].decodeTimeStamp, timeOffset);
                        }
                    }
                    CMSampleBufferCreateCopyWithNewTiming(kCFAllocatorDefault,
                                                          sampleBuffer,
                                                          timingCount,
                                                          timings.constData(),
                                                          &adjustedBuffer);
                }
            }

            BOOL audioOk = [audioWriterInput appendSampleBuffer:(adjustedBuffer ? adjustedBuffer : sampleBuffer)];
            if (adjustedBuffer) {
                CFRelease(adjustedBuffer);
            }
            CFRelease(sampleBuffer);

            if (!audioOk) {
                break;
            }
        }
        [audioWriterInput markAsFinished];
    }

    dispatch_semaphore_t finishSem = dispatch_semaphore_create(0);
    [assetWriter finishWritingWithCompletionHandler:^{
        dispatch_semaphore_signal(finishSem);
    }];
    dispatch_semaphore_wait(finishSem, DISPATCH_TIME_FOREVER);

    if (assetWriter.status != AVAssetWriterStatusCompleted) {
        QString errDesc = assetWriter.error ? QString::fromNSString([assetWriter.error localizedDescription])
                                            : QStringLiteral("Unknown error");
        QFile::remove(cfg.outputFile);
        outErrorMessage = i18n("Failed to finalize video file: %1", errDesc);
        return EncodeResult::Failed;
    }

    return EncodeResult::Completed;
}
