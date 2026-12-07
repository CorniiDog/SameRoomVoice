#pragma once
#include <QAudioDevice>
#include <QAudioFormat>
namespace srv {
inline QAudioFormat inputFormatFor(const QAudioDevice& device, int sampleRate) {
    QAudioFormat format;
    format.setSampleRate(sampleRate);
    for (auto sampleFormat : {QAudioFormat::Float, QAudioFormat::Int32, QAudioFormat::Int16}) {
        format.setSampleFormat(sampleFormat);
        for (int channels : {1, 2}) {
            format.setChannelCount(channels);
            if (device.isFormatSupported(format)) return format;
        }
    }
    return {};
}
inline QAudioFormat nativeOutputFormatFor(const QAudioDevice& device, int sampleRate) {
    QAudioFormat format;
    format.setSampleRate(sampleRate);
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int32);
    return device.isFormatSupported(format) ? format : QAudioFormat{};
}
inline QAudioFormat cableOutputFormatFor(const QAudioDevice& device, int sampleRate) {
    QAudioFormat format;
    format.setSampleRate(sampleRate);
    for (auto sampleFormat : {QAudioFormat::Int32, QAudioFormat::Float, QAudioFormat::Int16}) {
        format.setSampleFormat(sampleFormat);
        for (int channels : {2, 1}) {
            format.setChannelCount(channels);
            if (device.isFormatSupported(format)) return format;
        }
    }
    return {};
}
}
