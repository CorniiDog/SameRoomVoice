// A real installed-driver transport probe, not a CTest fixture.
// Opens only verified SRV endpoints; never opens speakers or a physical microphone.
#include "platform/windows/NativeEndpoints.hpp"
#include "platform/windows/VbCableInstaller.hpp"
#include "platform/windows/MicrophonePrivacy.hpp"
#include <QCoreApplication>
#include <QAudioSource>
#include <QAudioSink>
#include <QAudioFormat>
#include <QBuffer>
#include "PcmRoundTripCheck.hpp"
#include "platform/windows/AudioFormats.hpp"
#include <bit>
#include <QIODevice>
#include <QElapsedTimer>
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
constexpr int rate=srv::probe::rate, channels=2, frames=rate*5;
void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
void pump() { QCoreApplication::processEvents(); QThread::msleep(2); }
QAudioFormat format() {
    QAudioFormat f;
    f.setSampleRate(rate); f.setChannelCount(channels); f.setSampleFormat(QAudioFormat::Int32);
    return f;
}
void encode(uchar* p, QAudioFormat::SampleFormat format, double value) {
    switch (format) {
        case QAudioFormat::Int16:
            qToLittleEndian<qint16>(static_cast<qint16>(std::lrint(value*32767.0)),p); break;
        case QAudioFormat::Int32:
            qToLittleEndian<qint32>(static_cast<qint32>(std::llround(value*2147483647.0)),p); break;
        case QAudioFormat::Float:
            qToLittleEndian<quint32>(std::bit_cast<quint32>(static_cast<float>(value)),p); break;
        default: throw std::runtime_error("Unsupported encode format");
    }
}
double decode(const uchar* p, QAudioFormat::SampleFormat format) {
    switch (format) {
        case QAudioFormat::Int16: return qFromLittleEndian<qint16>(p)/32768.0;
        case QAudioFormat::Int32: return qFromLittleEndian<qint32>(p)/2147483648.0;
        case QAudioFormat::Float: return std::bit_cast<float>(qFromLittleEndian<quint32>(p));
        default: throw std::runtime_error("Unsupported decode format");
    }
}
struct Signal {
    QByteArray bytes;
    std::vector<double> left,right;
    Signal(const QAudioFormat& fmt,bool mono):bytes(frames*fmt.bytesPerFrame(),0),left(frames),right(frames) {
        std::uint32_t state=0x6ac21e53;
        double a=0,b=0;
        auto next=[&] {
            state^=state<<13; state^=state>>17; state^=state<<5;
            return static_cast<double>(state)/2147483648.0-1.0;
        };
        for(int i=0;i<frames;++i) {
            a=.97*a+.03*next(); b=.97*b+.03*next();
            left[i]=a*.8; right[i]=mono?left[i]:b*.8;
            auto* p=reinterpret_cast<uchar*>(bytes.data())+i*fmt.bytesPerFrame();
            encode(p,fmt.sampleFormat(),left[i]);
            if(fmt.channelCount()==2) encode(p+fmt.bytesPerSample(),fmt.sampleFormat(),right[i]);
        }
    }
};
bool verify(const std::vector<double>& expected,const std::vector<double>& got,const char* channel) {
    int last=-1;
    bool allValid=true;
    for(int second=1;second<=3;++second) {
        const int start=second*rate;
        const auto m=srv::probe::match(expected,got,start,last<0?0:last+rate-rate/5,
            last<0?static_cast<int>(got.size()):last+rate+rate/5);
        std::cout<<channel<<" source second "<<second<<": match frame "<<m.offset
                 <<", correlation "<<m.correlation<<", RMS ratio "<<m.gain<<std::endl;
        if (last >= 0)
            std::cout << channel << " window offset change: " << m.offset-last-rate << " frames\n";
        const bool valid=srv::probe::valid(m);
        const bool continuity=last<0 || srv::probe::continuous(last,m.offset);
        if (!valid || !continuity)
            std::cout << "PCM_WINDOW_FAIL: " << channel << " second=" << second
                      << " signal_valid=" << valid << " continuous=" << continuity << std::endl;
        allValid &= valid && continuity;
        // On failure, search the next window independently for diagnostics.
        // Never allow a later successful window to turn a failure into PASS.
        last=valid?m.offset:-1;
    }
    return allValid;
}

// In-memory capture device records delivery timing without logging in the
// real-time callback. Qt may aggregate WASAPI packets: these are delivery
// batches, not native packet discontinuity flags.
class TimedCaptureBuffer final : public QBuffer {
    const int bytesPerFrame_;
    const qint64 maxBytes_;
    QElapsedTimer clock_;
    qint64 previousNs_=0, maxGapNs_=0, maxBatchFrames_=0;
    qint64 deliveries_=0;
    bool measuring_=false;
public:
    TimedCaptureBuffer(QByteArray* data,int bytesPerFrame,qint64 maxBytes)
        : QBuffer(data), bytesPerFrame_(bytesPerFrame), maxBytes_(maxBytes) {}
    void beginMeasurement() {
        clock_.start();
        previousNs_=0;
        maxGapNs_=maxBatchFrames_=deliveries_=0;
        measuring_=true;
    }
    void endMeasurement() { measuring_=false; }
    void report() const {
        std::cout << "PCM_CAPTURE_DELIVERY: batches=" << deliveries_
                  << " max_gap_ms=" << maxGapNs_/1000000.0
                  << " max_batch_frames=" << maxBatchFrames_ << std::endl;
    }
protected:
    qint64 writeData(const char* data,qint64 length) override {
        if (length<0 || pos()>maxBytes_ || length>maxBytes_-pos()) return -1;
        if (measuring_ && length>0) {
            const auto now=clock_.nsecsElapsed();
            maxGapNs_=std::max(maxGapNs_,now-previousNs_);
            previousNs_=now;
            maxBatchFrames_=std::max(maxBatchFrames_,length/bytesPerFrame_);
            ++deliveries_;
        }
        return QBuffer::writeData(data,length);
    }
};
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    if (app.arguments().contains("--runtime-check")) {
        std::cout << "PASS: installed probe runtime started; Qt " << qVersion() << std::endl;
        return 0;
    }
    if (app.arguments().contains("--microphone-privacy-denied") ||
        app.arguments().contains("--microphone-privacy-not-denied")) {
        const bool denied = srv::microphonePrivacyDenied();
        std::cout << "Microphone privacy: " << (denied ? "Explicitly denied" : "No explicit denial detected") << std::endl;
        return denied == app.arguments().contains("--microphone-privacy-denied") ? 0 : 1;
    }
    if (app.arguments().contains("--list")) {
        std::cout << srv::audioEndpointReport().toStdString() << std::endl;
        return 0;
    }
    if (app.arguments().contains("--vbcable-present") ||
        app.arguments().contains("--vbcable-missing")) {
        QString diagnostic;
        const auto state = srv::vbCableInstallation(nullptr, &diagnostic);
        if (!diagnostic.isEmpty())
            std::cout << "VB-CABLE installation diagnostic: " << diagnostic.toStdString() << std::endl;
        const bool present = app.arguments().contains("--vbcable-present");
        std::cout << "VB-CABLE installation state: " <<
            (state == srv::CableInstallation::Present ? "Present" :
             state == srv::CableInstallation::Missing ? "Missing" : "Unknown") << std::endl;
        return state == (present ? srv::CableInstallation::Present : srv::CableInstallation::Missing) ? 0 : 1;
    }
    const bool vbCable = app.arguments().contains("--vbcable");
    try {
        srv::NativeEndpoints endpoints;
        QElapsedTimer wait; wait.start();
        do {
            endpoints=vbCable ? srv::findVbCableEndpoints() : srv::findNativeEndpoints();
            if(endpoints.available()) break;
            pump();
        } while(wait.elapsed()<30000);
        if (!endpoints.available()) std::cerr << srv::audioEndpointReport().toStdString() << std::endl;
        check(endpoints.available(),"exactly one verified capture/render pair required");
        std::cout<<"Verified render: "<<endpoints.render.description().toStdString()
                 <<"\nVerified capture: "<<endpoints.capture.description().toStdString()<<std::endl;
        const auto renderFmt=vbCable ? srv::cableOutputFormatFor(endpoints.render,rate) : format();
        const auto captureFmt=vbCable ? srv::inputFormatFor(endpoints.capture,rate) : format();
        check(renderFmt.isValid() && captureFmt.isValid() &&
              endpoints.render.isFormatSupported(renderFmt) && endpoints.capture.isFormatSupported(captureFmt),
              "No supported application audio format on verified endpoint");
        const int outBytes=renderFmt.bytesPerFrame(), inBytes=captureFmt.bytesPerFrame();
        std::cout<<"Render format: "<<renderFmt.sampleRate()<<" Hz, "<<renderFmt.channelCount()
                 <<" channels, sampleFormat="<<static_cast<int>(renderFmt.sampleFormat())
                 <<"; capture format: "<<captureFmt.sampleRate()<<" Hz, "<<captureFmt.channelCount()
                 <<" channels, sampleFormat="<<static_cast<int>(captureFmt.sampleFormat())<<std::endl;
        Signal signal(renderFmt,renderFmt.channelCount()==1 || captureFmt.channelCount()==1);
        // The complete deterministic signal is already available. Let Qt's
        // Windows audio backend pull directly from memory and prefill its
        // render buffer before it starts, instead of artificially throttling
        // the producer to 10 ms per polling iteration.
        QByteArray captured;
        captured.reserve(rate*inBytes*12);
        TimedCaptureBuffer captureBuffer(&captured,inBytes,rate*inBytes*12);
        QBuffer playbackBuffer(&signal.bytes);
        check(captureBuffer.open(QIODevice::WriteOnly) && playbackBuffer.open(QIODevice::ReadOnly),
              "could not open bounded in-memory PCM buffers");
        QAudioSource source(endpoints.capture,captureFmt);
        QAudioSink sink(endpoints.render,renderFmt);
        // A generous transport-test-only buffer keeps the isolated guest's
        // scheduling latency out of the known-signal integrity measurement.
        // The production app retains its intended 40 ms input buffer.
        const int captureMs=vbCable?500:100, renderMs=vbCable?500:40;
        const auto requestedCaptureBytes=srv::windowsCaptureBufferRequest(rate*inBytes*captureMs/1000);
        source.setBufferSize(requestedCaptureBytes);
        sink.setBufferSize(rate*outBytes*renderMs/1000);
        QElapsedTimer timing;
        timing.start();
        qint64 previousPoll=timing.nsecsElapsed(), maxPollGap=0, setupMaxPollGap=0;
        qint64 captureOpenMs=0, renderOpenMs=0;
        bool streaming=false;
        int captureErrors=0, renderErrors=0, prematureIdle=0;
        auto observe=[&] {
            const auto now=timing.nsecsElapsed();
            if (streaming) maxPollGap=std::max(maxPollGap, now-previousPoll);
            else setupMaxPollGap=std::max(setupMaxPollGap, now-previousPoll);
            previousPoll=now;
            check(captured.size()<=rate*inBytes*12,"capture buffer exceeded test bound");
        };
        QObject::connect(&source, &QAudioSource::stateChanged, &app, [&](QAudio::State state) {
            if (source.error()!=QAudio::NoError) ++captureErrors;
            std::cout << "Capture state=" << static_cast<int>(state)
                      << " error=" << static_cast<int>(source.error())
                      << " frames=" << captured.size()/inBytes
                      << " time_ms=" << timing.elapsed() << std::endl;
        });
        QObject::connect(&sink, &QAudioSink::stateChanged, &app, [&](QAudio::State state) {
            if (sink.error()!=QAudio::NoError) ++renderErrors;
            if (state==QAudio::IdleState && !playbackBuffer.atEnd()) ++prematureIdle;
            std::cout << "Render state=" << static_cast<int>(state)
                      << " error=" << static_cast<int>(sink.error())
                      << " supplied_frames=" << playbackBuffer.pos()/outBytes
                      << " time_ms=" << timing.elapsed() << std::endl;
        });
        auto report=[&] {
            std::cout << "PCM timing: active max event pump gap_ms=" << maxPollGap/1000000.0
                      << " setup max gap_ms=" << setupMaxPollGap/1000000.0
                      << " capture/render open_ms=" << captureOpenMs << "/" << renderOpenMs
                      << " target capture/render ms=" << captureMs << "/" << renderMs
                      << " capture request bytes=" << requestedCaptureBytes
                      << " reported buffer frames=" << source.bufferSize()/inBytes
                      << "/" << sink.bufferSize()/outBytes
                      << " actual buffer ms=" << 1000.0*source.bufferSize()/inBytes/rate
                      << "/" << 1000.0*sink.bufferSize()/outBytes/rate
                      << " supplied_frames=" << playbackBuffer.pos()/outBytes
                      << " captured_frames=" << captured.size()/inBytes
                      << " render_processed_us=" << sink.processedUSecs()
                      << " capture_processed_us=" << source.processedUSecs()
                      << " premature_render_idle=" << prematureIdle
                      << " capture_errors=" << captureErrors << " render_errors=" << renderErrors
                      << std::endl;
            captureBuffer.report();
        };
        auto openedAt=timing.elapsed();
        source.start(&captureBuffer);
        captureOpenMs=timing.elapsed()-openedAt;
        if (source.error()!=QAudio::NoError || source.state()==QAudio::StoppedState) {
            report(); throw std::runtime_error("capture start failed");
        }
        // Log negotiated buffer sizes before streaming. On the pinned Qt
        // build the earlier 250 ms request yielded only 25 ms of capture.
        std::cout << "PCM_CAPTURE_BUFFER: target_ms=" << captureMs
                  << " request_bytes=" << requestedCaptureBytes
                  << " allocated_bytes=" << source.bufferSize()
                  << " allocated_ms=" << 1000.0*source.bufferSize()/inBytes/rate << std::endl;
        if (vbCable && source.bufferSize()/inBytes<rate/4) {
            report(); throw std::runtime_error("VB-CABLE capture buffer shorter than 250 ms after units correction");
        }
        wait.restart();
        while(wait.elapsed()<150){pump();observe();}
        openedAt=timing.elapsed();
        sink.start(&playbackBuffer);
        renderOpenMs=timing.elapsed()-openedAt;
        observe();
        if (sink.error()!=QAudio::NoError || sink.state()==QAudio::StoppedState) {
            report(); throw std::runtime_error("render start failed");
        }
        if (vbCable && sink.bufferSize()/outBytes<rate/4) {
            report(); throw std::runtime_error("VB-CABLE render buffer shorter than 250 ms");
        }
        qint64 drainedAt=-1;
        const int tailMs=vbCable?1000:500;
        previousPoll=timing.nsecsElapsed();
        streaming=true;
        captureBuffer.beginMeasurement();
        wait.restart();
        while(wait.elapsed()<10000) {
            pump(); observe();
            if (source.error()!=QAudio::NoError || source.state()==QAudio::StoppedState ||
                sink.error()!=QAudio::NoError || sink.state()==QAudio::StoppedState ||
                captureErrors || renderErrors || prematureIdle) {
                report(); throw std::runtime_error("PCM transport stopped or underrun before completion");
            }
            // Qt reports Idle only after the preloaded data has drained from
            // the render client. Keep capture active for the cable's tail.
            if (playbackBuffer.atEnd() && sink.state()==QAudio::IdleState) {
                if (drainedAt<0) drainedAt=wait.elapsed();
                if (wait.elapsed()-drainedAt>=tailMs) break;
            }
        }
        captureBuffer.endMeasurement();
        report();
        const bool complete=playbackBuffer.atEnd() && drainedAt>=0 && wait.elapsed()-drainedAt>=tailMs;
        sink.stop(); source.stop();
        captureBuffer.close(); playbackBuffer.close();
        check(complete,"timed out sending and draining PCM");
        check(captured.size()%inBytes==0 && captured.size()>=rate*inBytes*4,
              "insufficient or misaligned capture");
        std::vector<double> left,right;
        for(qsizetype i=0;i<captured.size();i+=inBytes) {
            const auto* p=reinterpret_cast<const uchar*>(captured.constData()+i);
            left.push_back(decode(p,captureFmt.sampleFormat()));
            if(captureFmt.channelCount()==2)
                right.push_back(decode(p+captureFmt.bytesPerSample(),captureFmt.sampleFormat()));
        }
        const bool leftValid=verify(signal.left,left,"left/mono");
        const bool rightValid=captureFmt.channelCount()!=2 || verify(signal.right,right,"right");
        check(leftValid && rightValid,"PCM round trip correlation, amplitude or continuity failure");
        std::cout << "PASS: installed " << (vbCable ? "VB-CABLE" : "SRV") << " negotiated-format PCM round trip\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1;
    }
}
