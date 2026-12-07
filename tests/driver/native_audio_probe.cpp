// A real installed-driver transport probe, not a CTest fixture.
// Opens only verified SRV endpoints; never opens speakers or a physical microphone.
#include "platform/windows/NativeEndpoints.hpp"
#include "platform/windows/VbCableInstaller.hpp"
#include <QCoreApplication>
#include <QApplication>
#include <memory>
#include <cstring>
#include <QAudioSource>
#include <QAudioSink>
#include <QAudioFormat>
#include "platform/windows/AudioFormats.hpp"
#include <bit>
#include <QLoggingCategory>
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#endif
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
constexpr int rate=48000, channels=2, frames=rate*5;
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
struct Match { int offset=-1; double correlation=-1, gain=0; };
Match match(const std::vector<double>& expected,const std::vector<double>& got,
            int sourceStart,int lower,int upper) {
    constexpr int span=rate/5, decimation=12;
    lower=std::max(0,lower);
    upper=std::min(upper,static_cast<int>(got.size())-span);
    Match best;
    auto evaluate=[&](int pos) {
        double aa=0,bb=0,ab=0;
        for(int j=0;j<span;j+=decimation) {
            const double a=expected[sourceStart+j],b=got[pos+j];
            aa+=a*a; bb+=b*b; ab+=a*b;
        }
        const auto corr=aa>0 && bb>1e-12 ? ab/std::sqrt(aa*bb) : -1.;
        if(corr>best.correlation) best={pos,corr,std::sqrt(bb/aa)};
    };
    for(int pos=lower;pos<=upper;pos+=8) evaluate(pos);
    if(best.offset>=0) {
        const auto center=best.offset;
        for(int pos=std::max(lower,center-8);pos<=std::min(upper,center+8);++pos)
            evaluate(pos);
    }
    return best;
}
void verify(const std::vector<double>& expected,const std::vector<double>& got,const char* channel) {
    int last=-1;
    for(int second=1;second<=3;++second) {
        const int start=second*rate;
        const auto m=match(expected,got,start,last<0?0:last+rate-rate/5,
            last<0?static_cast<int>(got.size()):last+rate+rate/5);
        std::cout<<channel<<" source second "<<second<<": match frame "<<m.offset
                 <<", correlation "<<m.correlation<<", RMS ratio "<<m.gain<<std::endl;
        check(m.offset>=0 && m.correlation>=.90 && m.gain>=.70 && m.gain<=1.30,
              "PCM round trip correlation or amplitude failure");
        if(last>=0) check(std::abs(m.offset-last-rate)<=rate/50,
                         "excessive sample discontinuity between matched windows");
        last=m.offset;
    }
}
}
int main(int argc,char** argv) {
    bool guiContext=false;
    for(int i=1;i<argc;++i) if(std::strcmp(argv[i],"--gui-context")==0) guiContext=true;
    std::unique_ptr<QCoreApplication> application;
    if(guiContext) application=std::make_unique<QApplication>(argc,argv);
    else application=std::make_unique<QCoreApplication>(argc,argv);
    auto& app=*application;
    std::cout << "Application context: " << (guiContext?"QApplication":"QCoreApplication") << std::endl;
    // Always capture Qt audio warnings in CI/serial logs, even if the runner's
    // normal debug-output handler is not visible in the process transcript.
    qInstallMessageHandler([](QtMsgType type,const QMessageLogContext& ctx,const QString& msg) {
        if (type == QtDebugMsg && (!ctx.category || !QByteArray(ctx.category).startsWith("qt.multimedia"))) return;
        std::cerr << (ctx.category ? ctx.category : "Qt") << ": " << msg.toStdString() << std::endl;
    });
    QLoggingCategory::setFilterRules("qt.multimedia.*.debug=true\nqt.multimedia.*.warning=true");
    if (app.arguments().contains("--list")) {
        std::cout << srv::audioEndpointReport().toStdString() << std::endl;
        return 0;
    }
    if (app.arguments().contains("--vbcable-present") ||
        app.arguments().contains("--vbcable-missing")) {
        const auto state = srv::vbCableInstallation();
        const bool present = app.arguments().contains("--vbcable-present");
        std::cout << "VB-CABLE installation state: " <<
            (state == srv::CableInstallation::Present ? "Present" :
             state == srv::CableInstallation::Missing ? "Missing" : "Unknown") << std::endl;
        return state == (present ? srv::CableInstallation::Present : srv::CableInstallation::Missing) ? 0 : 1;
    }
    const bool matrix = app.arguments().contains("--diagnose-vbcable");
#ifdef _WIN32
    // Qt GUI and worker processes can have different COM initialization.
    // This switch is only for the isolated diagnostic experiment.
    struct ComExperiment {
        HRESULT hr = E_FAIL;
        explicit ComExperiment(bool enabled) {
            if (enabled) {
                hr = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
                std::cerr << "Explicit COM MTA initialization: 0x" << std::hex
                          << static_cast<unsigned long>(hr) << std::dec << std::endl;
            }
        }
        ~ComExperiment() { if (SUCCEEDED(hr)) CoUninitialize(); }
    } comExperiment(app.arguments().contains("--com-mta"));
#endif
    const bool vbCable = matrix || app.arguments().contains("--vbcable");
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
        if (matrix) {
            std::cout << "Diagnostic capture endpoint ID: " << endpoints.capture.id().toStdString()
                      << "\nDiagnostic render endpoint ID: " << endpoints.render.id().toStdString() << std::endl;
            std::cout << "=== Native WASAPI capture ===\n"
                      << srv::vbCableStreamDiagnostic(endpoints.capture.id(),false).toStdString()
                      << "\n=== Native WASAPI playback ===\n"
                      << srv::vbCableStreamDiagnostic(endpoints.render.id(),true).toStdString() << std::endl;
            auto describe=[](const QAudioFormat& f) {
                return QString("%1 Hz, %2 ch, format %3").arg(f.sampleRate())
                    .arg(f.channelCount()).arg(static_cast<int>(f.sampleFormat())).toStdString();
            };
            bool captureWorked=false, renderWorked=false;
            for (bool render : {false,true}) {
                const auto dev=render?endpoints.render:endpoints.capture;
                const auto preferred=dev.preferredFormat();
                std::cout<<(render?"Render":"Capture")<<" preferred: "<<describe(preferred)<<std::endl;
                QList<QAudioFormat> candidates{preferred};
                for(int hz : {48000,44100})
                    for(int ch : {2,1})
                        for(auto sf : {QAudioFormat::Float,QAudioFormat::Int16,QAudioFormat::Int32}) {
                            QAudioFormat fmt;
                            fmt.setSampleRate(hz); fmt.setChannelCount(ch); fmt.setSampleFormat(sf);
                            if(dev.isFormatSupported(fmt) && !candidates.contains(fmt)) candidates.append(fmt);
                        }
                for(const auto& fmt:candidates) {
                    if(!fmt.isValid() || !dev.isFormatSupported(fmt)) continue;
                    qint64 bytes=0;
                    int error=0,state=0;
                    if(render) {
                        QAudioSink sink(dev,fmt);
                        sink.setBufferSize(fmt.bytesForDuration(100000));
                        auto* io=sink.start();
                        if(io) {
                            QByteArray silence(fmt.bytesForDuration(20000),0);
                            QElapsedTimer timer;timer.start();
                            while(timer.elapsed()<300) {
                                pump();
                                if(sink.bytesFree()>=silence.size()) {
                                    auto n=io->write(silence);
                                    if(n>0) bytes+=n;
                                }
                            }
                        }
                        error=static_cast<int>(sink.error()); state=static_cast<int>(sink.state());
                        sink.stop();
                    } else {
                        QAudioSource source(dev,fmt);
                        source.setBufferSize(fmt.bytesForDuration(100000));
                        auto* io=source.start();
                        if(io) {
                            QElapsedTimer timer;timer.start();
                            while(timer.elapsed()<300) { pump();bytes+=io->readAll().size(); }
                        }
                        error=static_cast<int>(source.error()); state=static_cast<int>(source.state());
                        source.stop();
                    }
                    std::cout<<(render?"Render":"Capture")<<" "<<describe(fmt)
                        <<" error="<<error<<" state="<<state<<" bytes="<<bytes<<std::endl;
                    if(error==0 && bytes>0) {
                        if(render) renderWorked=true; else captureWorked=true;
                    }
                }
            }
            std::cout<<"Diagnostic matrix: capture="<<captureWorked<<" render="<<renderWorked
                <<"; this does not validate sample integrity."<<std::endl;
            return captureWorked&&renderWorked?0:1;
        }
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
        QAudioSource source(endpoints.capture,captureFmt);
        QAudioSink sink(endpoints.render,renderFmt);
        source.setBufferSize(rate*inBytes/10);
        sink.setBufferSize(rate*outBytes/25);
        auto* in=source.start();
        if (!in || source.error()!=QAudio::NoError || source.state()==QAudio::StoppedState) {
            std::cerr << "Qt capture open: error=" << static_cast<int>(source.error())
                      << ", state=" << static_cast<int>(source.state()) << std::endl;
            source.stop();
            if (vbCable) std::cerr << srv::vbCableStreamDiagnostic(endpoints.capture.id(),false).toStdString() << std::endl;
            throw std::runtime_error("capture start failed");
        }
        QByteArray captured;
        auto read=[&] {
            captured+=in->readAll();
            check(captured.size()<=rate*inBytes*12,"capture buffer exceeded test bound");
            check(source.error()==QAudio::NoError && source.state()!=QAudio::StoppedState,
                  "capture stopped");
        };
        wait.restart();
        while(wait.elapsed()<150){pump();read();}
        auto* out=sink.start();
        if (!out || sink.error()!=QAudio::NoError || sink.state()==QAudio::StoppedState) {
            std::cerr << "Qt render open: error=" << static_cast<int>(sink.error())
                      << ", state=" << static_cast<int>(sink.state()) << std::endl;
            sink.stop(); source.stop();
            if (vbCable) std::cerr << srv::vbCableStreamDiagnostic(endpoints.render.id(),true).toStdString() << std::endl;
            throw std::runtime_error("render start failed");
        }
        qint64 written=0;
        qint64 finishedAt=-1;
        wait.restart();
        while(wait.elapsed()<10000) {
            pump(); read();
            if(written<signal.bytes.size()) {
                const qint64 available=std::min<qint64>({sink.bytesFree(),signal.bytes.size()-written,
                                                rate*outBytes/100});
                const qint64 n=available-available%outBytes;
                if(n>0) {
                    const auto count=out->write(signal.bytes.constData()+written,n);
                    check(count>=0,"render write failed");
                    written+=count;
                }
                check(sink.error()==QAudio::NoError && sink.state()!=QAudio::StoppedState,
                      "render stopped");
            } else {
                if(finishedAt<0) finishedAt=wait.elapsed();
                if(wait.elapsed()-finishedAt>400) break;
            }
        }
        sink.stop(); source.stop();
        check(written==signal.bytes.size(),"timed out sending PCM");
        check(captured.size()%inBytes==0 && captured.size()>=rate*inBytes*4,
              "insufficient or misaligned capture");
        std::vector<double> left,right;
        for(qsizetype i=0;i<captured.size();i+=inBytes) {
            const auto* p=reinterpret_cast<const uchar*>(captured.constData()+i);
            left.push_back(decode(p,captureFmt.sampleFormat()));
            if(captureFmt.channelCount()==2)
                right.push_back(decode(p+captureFmt.bytesPerSample(),captureFmt.sampleFormat()));
        }
        verify(signal.left,left,"left/mono");
        if(captureFmt.channelCount()==2) verify(signal.right,right,"right");
        std::cout << "PASS: installed " << (vbCable ? "VB-CABLE" : "SRV") << " negotiated-format PCM round trip\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1;
    }
}
