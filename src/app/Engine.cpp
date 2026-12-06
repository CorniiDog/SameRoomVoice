#include "app/Engine.hpp"
#include "protocol/RoomCipher.hpp"
#include "network/ReferenceTimeline.hpp"
#include "dsp/algorithms/synchronization/ReferenceSynchronizer.hpp"
#include "dsp/algorithms/synchronization/DriftResampler.hpp"
#include "platform/windows/NativeEndpoints.hpp"
#include "audio/PcmConversion.hpp"
#include "audio/ComparisonWav.hpp"
#include <QSaveFile>
#include <QAudioSource>
#include <QAudioSink>
#include <QAudioFormat>
#include <QDateTime>
#include <QIODevice>
#include <QTimer>
#include <QUdpSocket>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QtEndian>
#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <cmath>
#include <cstdlib>
#include <limits>
namespace srv {
namespace {using namespace std::chrono_literals;
std::int64_t nowUs(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
// Source-local monotonic observations are independent of wall-clock changes.
std::int64_t steadyUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
QAudioFormat inputFormatFor(const QAudioDevice& device) {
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
QAudioFormat nativeOutputFormatFor(const QAudioDevice& device) {
    QAudioFormat format;
    format.setSampleRate(sampleRate);
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int32);
    return device.isFormatSupported(format) ? format : QAudioFormat{};
}
std::int16_t pcm(float x){return static_cast<std::int16_t>(std::lrint(std::clamp(x,-1.f,.999969f)*32768.f));}
}
class AudioWorker final : public QObject {
    Shared& s;
    Engine* owner;
    QAudioSource* source = nullptr;
    QAudioSink* sink = nullptr;
    QIODevice *in = nullptr, *out = nullptr;
    QTimer* timer = nullptr;
    QByteArray pending, writePending;
    QAudioFormat inFmt, outFmt;
    std::int64_t nextTime = 0;
    std::uint64_t clockStream = 0, sampleIndex = 0;
    bool diagnosticMode = false;
    std::unique_ptr<QSaveFile> recording;
    unsigned recordedBlocks = 0;
    std::int64_t lastRecordedTime = 0;
    std::int64_t recordingStartUs = 0;

    template<class Buffer>
    bool writeRecording(const Buffer& data) {
        return recording->write(reinterpret_cast<const char*>(data.data()),
                                static_cast<qint64>(data.size())) == static_cast<qint64>(data.size());
    }
    void failRecording(const QString& detail) {
        if (recording) recording->cancelWriting();
        recording.reset();
        emit owner->comparisonState(false, detail);
    }

public:
    AudioWorker(Shared& shared, Engine* engine) : s(shared), owner(engine) {}

    void finishComparison() {
        if (!recording) return;
        if (!recordedBlocks) {
            failRecording("No processed audio received; no file saved.");
            return;
        }
        if (!recording->seek(0) || !writeRecording(ComparisonWav::header(recordedBlocks))
            || !recording->commit()) {
            failRecording("Comparison could not be saved.");
            return;
        }
        const auto path = recording->fileName();
        recording.reset();
        emit owner->comparisonState(false,
            QString("Saved %1 seconds: %2 (left raw, right filtered)")
                .arg(recordedBlocks / 100.0, 0, 'f', 2).arg(path));
    }

    void beginComparison(const QString& path) {
        if (!diagnosticMode || !s.audioReady || recording) {
            emit owner->comparisonState(false, "Start diagnostic audio first.");
            return;
        }
        recording = std::make_unique<QSaveFile>(path);
        recordedBlocks = 0;
        lastRecordedTime = 0;
        recordingStartUs = nowUs();
        if (!recording->open(QIODevice::WriteOnly) ||
            !writeRecording(ComparisonWav::header(0))) {
            failRecording("Could not open the selected WAV file.");
            return;
        }
        emit owner->comparisonState(true, "Recording comparison (maximum 60 seconds).");
    }

    void stop() {
        finishComparison();
        s.audioReady = false;
        if (timer) { timer->stop(); delete timer; timer = nullptr; }
        if (source) { source->stop(); delete source; source = nullptr; }
        if (sink) { sink->stop(); delete sink; sink = nullptr; }
        in = out = nullptr;
        pending.clear();
        writePending.clear();
        nextTime = 0;
        ProcessedFrame stale;
        while (s.output.pop(stale)) {}
        ++s.generation;
    }

    void start(QAudioDevice input, QAudioDevice output, bool diagnostics) {
        stop();
        diagnosticMode = diagnostics;
        if (input.isNull() || !isExternalCaptureEndpoint(input.id()) ||
            (!diagnostics && (output.isNull() || !isNativeRenderEndpoint(output.id())))) {
            emit owner->notice("Microphone or native endpoint could not be verified.");
            return;
        }
        inFmt = inputFormatFor(input);
        outFmt = diagnostics ? QAudioFormat{} : nativeOutputFormatFor(output);
        if (!inFmt.isValid() || (!diagnostics && !outFmt.isValid())) {
            emit owner->notice("48 kHz microphone input and, in native mode, stereo PCM32 output are required.");
            return;
        }
        source = new QAudioSource(input, inFmt, this);
        source->setBufferSize(4 * blockSize * inFmt.bytesPerFrame());
        in = source->start();
        if (!diagnostics) {
            sink = new QAudioSink(output, outFmt, this);
            sink->setBufferSize(4 * blockSize * outFmt.bytesPerFrame());
            out = sink->start();
        }
        if (!in || source->error() != QAudio::NoError || source->state() == QAudio::StoppedState ||
            (!diagnostics && (!out || sink->error() != QAudio::NoError ||
                              sink->state() == QAudio::StoppedState))) {
            stop();
            emit owner->notice("Could not open selected audio devices.");
            return;
        }
        s.audioReady = true;
        connect(in, &QIODevice::readyRead, this, [this] { capture(); });
        timer = new QTimer(this);
        timer->setTimerType(Qt::PreciseTimer);
        timer->setInterval(3);
        connect(timer, &QTimer::timeout, this, [this] {
            if (source->state() == QAudio::StoppedState ||
                (sink && sink->state() == QAudio::StoppedState)) {
                s.audioReady = false;
                finishComparison();
                return;
            }
            capture();
            play();
        });
        timer->start();
    }

    void capture() {
        if (!in || !s.audioReady) return;
        pending += in->readAll();
        const int stride = inFmt.bytesPerFrame(), bytes = blockSize * stride;
        if (pending.size() > bytes * 20) {
            pending.remove(0, ((pending.size() - bytes * 4) / stride) * stride);
            nextTime = 0;
            ++s.dropped;
        }
        const auto estimated = nowUs() - static_cast<std::int64_t>(pending.size() / stride)
            * 1000000 / sampleRate;
        // Keep the legacy nominal grid unchanged between discontinuities.
        // Observe the number of delivered sample frames against monotonic time
        // separately; network arrival jitter cannot affect these observations.
        if (!nextTime || std::llabs(nextTime - estimated) > 100000) {
            nextTime = estimated;
            ++clockStream;
            sampleIndex = 0;
        }
        auto observed = steadyUs() - static_cast<std::int64_t>(pending.size() / stride)
            * 1000000 / sampleRate;
        while (pending.size() >= bytes) {
            TimedFrame frame;
            frame.timeUs = nextTime;
            frame.clock = {clockStream, sampleIndex, observed, nextTime};
            sampleIndex += blockSize;
            observed += 10000;
            nextTime += 10000;
            const auto* p = reinterpret_cast<const uchar*>(pending.constData());
            for (int i = 0; i < blockSize; ++i) {
                float sum = 0;
                for (int c = 0; c < inFmt.channelCount(); ++c) {
                    const float value = inFmt.normalizedSampleValue(p + i * stride + c * inFmt.bytesPerSample());
                    if (std::isfinite(value)) sum += value;
                }
                frame.samples[i] = sum / inFmt.channelCount();
            }
            pending.remove(0, bytes);
            if (!s.capture.push(frame)) ++s.dropped;
        }
    }

    void play() {
        if (!s.audioReady) return;
        ProcessedFrame frame;
        while (s.output.pop(frame)) {
            if (diagnosticMode) {
                if (recording && frame.timeUs >= recordingStartUs) {
                    // Exclude queued microphone blocks from before recording consent.
                    // Do not silently concatenate discontinuous audio in a measurement.
                    if (lastRecordedTime && frame.timeUs != lastRecordedTime + 10000) {
                        failRecording("Audio discontinuity; comparison discarded. Retry after audio stabilizes.");
                        continue;
                    }
                    if (!writeRecording(ComparisonWav::encode(frame.raw, frame.cleaned))) {
                        failRecording("Comparison write failed.");
                        continue;
                    }
                    lastRecordedTime = frame.timeUs;
                    if (++recordedBlocks >= ComparisonWav::maxBlocks) finishComparison();
                }
                continue;
            }
            if (!out) continue;
            if (writePending.size() > outFmt.bytesPerFrame() * blockSize * 6) {
                writePending.clear();
                ++s.dropped;
            }
            QByteArray bytes(blockSize * outFmt.bytesPerFrame(), char(0));
            auto* p = reinterpret_cast<uchar*>(bytes.data());
            for (int i = 0; i < blockSize; ++i)
                for (int c = 0; c < outFmt.channelCount(); ++c)
                    qToLittleEndian<qint32>(floatToPcm32(frame.cleaned[i]),
                        p + i * outFmt.bytesPerFrame() + 4 * c);
            writePending += bytes;
        }
        if (out && !writePending.isEmpty()) {
            auto n = out->write(writePending.constData(),
                std::max<qint64>(0, std::min<qint64>(writePending.size(), sink->bytesFree())));
            if (n > 0) writePending.remove(0, n);
        }
    }
};
class NetworkWorker final:public QObject {
 Shared& s; Engine* owner; QUdpSocket* socket=nullptr; QTimer* timer=nullptr; std::unique_ptr<RoomCipher> cipher; QHostAddress group; std::uint64_t session=0; std::uint32_t sequence=0; bool requested=false; std::int64_t nextHeartbeat=0,nextRetry=0; static constexpr quint16 port=45862;
 struct Seen {ReplayWindow replay; std::int64_t last=0;};std::map<std::uint64_t,Seen> seen;
public:
 NetworkWorker(Shared& sh,Engine* e):s(sh),owner(e){}
 void closeSocket(){s.joined=false;if(socket){socket->close();delete socket;socket=nullptr;}s.peers=0;++s.generation;}
 void stop(){requested=false;closeSocket();seen.clear();cipher.reset();if(timer){timer->stop();delete timer;timer=nullptr;}TimedFrame f;while(s.transmit.pop(f)){};s.invalid=0;}
 void start(QString code){stop();try{cipher=std::make_unique<RoomCipher>(code.toStdString());group=QHostAddress(QString::fromStdString(cipher->multicastGroup()));session=randomSession();sequence=0;requested=true;nextHeartbeat=nextRetry=0;timer=new QTimer(this);timer->setTimerType(Qt::PreciseTimer);timer->setInterval(5);connect(timer,&QTimer::timeout,this,[this]{tick();});timer->start();tick();}catch(const std::exception& e){emit owner->notice(QString::fromUtf8(e.what()));stop();}}
 void join(){closeSocket();socket=new QUdpSocket(this);if(!socket->bind(QHostAddress::AnyIPv4,port,QUdpSocket::ShareAddress|QUdpSocket::ReuseAddressHint)||!socket->joinMulticastGroup(group)){closeSocket();emit owner->notice("Multicast unavailable; retrying. Check LAN and firewall.");return;}socket->setSocketOption(QAbstractSocket::MulticastTtlOption,1);socket->setSocketOption(QAbstractSocket::MulticastLoopbackOption,1);connect(socket,&QUdpSocket::readyRead,this,[this]{read();});s.joined=true;nextHeartbeat=0;}
 void send(std::span<const std::uint8_t> payload){if(!socket||!cipher)return;if(sequence==std::numeric_limits<std::uint32_t>::max()){session=randomSession();sequence=0;}auto b=cipher->seal(session,sequence++,currentEpoch(),payload);socket->writeDatagram(reinterpret_cast<const char*>(b.data()),b.size(),group,port);}
 void tick(){if(!requested)return;try{const auto now=nowUs();if(!s.joined&&now>=nextRetry){nextRetry=now+2000000;join();}TimedFrame f;if(!s.joined){while(s.transmit.pop(f)){}return;}if(now>=nextHeartbeat){const std::array<std::uint8_t,1> hb{1};send(hb);nextHeartbeat=now+1000000+static_cast<int>(session%50000);}
  while (s.transmit.pop(f)) {
      if (!s.audioReady || now-f.timeUs > 200000) continue;
      std::array<std::uint8_t, 1+8+blockSize*2> audio{};
      audio[0] = 2;
      qToBigEndian<quint64>(static_cast<quint64>(f.timeUs), audio.data()+1);
      for (int i=0; i<blockSize; ++i)
          qToLittleEndian<qint16>(pcm(f.samples[i]), audio.data()+9+i*2);
      send(audio);
      // Optional SRV1 extension: legacy clients ignore type 3 and still
      // receive exactly the same type 2 microphone stream.
      if (CaptureClock::valid(f.clock) &&
          f.clock.sampleIndex % CaptureClock::observationSamples == 0) {
          std::array<std::uint8_t, 33> metadata{};
          metadata[0] = 3;
          qToBigEndian<quint64>(static_cast<quint64>(f.clock.nominalUs), metadata.data()+1);
          qToBigEndian<quint64>(f.clock.stream, metadata.data()+9);
          qToBigEndian<quint64>(f.clock.sampleIndex, metadata.data()+17);
          qToBigEndian<quint64>(static_cast<quint64>(f.clock.observedUs), metadata.data()+25);
          send(metadata);
      }
  }
  int count=0;for(auto it=seen.begin();it!=seen.end();){if(now-it->second.last>180000000)it=seen.erase(it);else{if(now-it->second.last<5000000)++count;++it;}}s.peers=count;
 }catch(const std::exception& e){emit owner->notice(QString::fromUtf8(e.what()));closeSocket();nextRetry=nowUs()+2000000;}}
 void read() {
     try {
         while (socket && socket->hasPendingDatagrams()) {
             auto datagram = socket->receiveDatagram(1200).data();
             Packet packet;
             const auto raw = std::span(reinterpret_cast<const std::uint8_t*>(datagram.constData()),
                                        static_cast<std::size_t>(datagram.size()));
             if (!cipher->open(raw, currentEpoch(), packet)) { ++s.invalid; continue; }
             if (packet.session == session || packet.payload.empty()) continue;
             const auto type = packet.payload[0];
             if (!((type == 1 && packet.payload.size() == 1) ||
                   (type == 2 && packet.payload.size() == 1+8+blockSize*2) ||
                   (type == 3 && packet.payload.size() == 33))) continue;
             if (!seen.contains(packet.session) && seen.size() >= 1024) continue;
             auto& peer = seen[packet.session];
             if (!peer.replay.accept(packet.sequence)) continue;
             peer.last = nowUs();
             if (type == 1) continue;

             TimedFrame frame;
             frame.session = packet.session;
             frame.sequence = packet.sequence;
             const auto* bytes = packet.payload.data();
             const auto stamp = qFromBigEndian<quint64>(bytes+1);
             if (stamp > static_cast<quint64>(peer.last+2000000) ||
                 stamp < static_cast<quint64>(peer.last-2000000)) { ++s.invalid; continue; }
             frame.timeUs = static_cast<std::int64_t>(stamp);
             if (type == 2) {
                 for (int i=0; i<blockSize; ++i)
                     frame.samples[i] = qFromLittleEndian<qint16>(bytes+9+i*2)/32768.f;
             } else {
                 const auto observed = qFromBigEndian<quint64>(bytes+25);
                 if (observed > static_cast<quint64>(std::numeric_limits<std::int64_t>::max())) {
                     ++s.invalid; continue;
                 }
                 frame.clock = {qFromBigEndian<quint64>(bytes+9),
                                qFromBigEndian<quint64>(bytes+17),
                                static_cast<std::int64_t>(observed), frame.timeUs};
                 if (!CaptureClock::valid(frame.clock)) { ++s.invalid; continue; }
                 frame.clockOnly = true;
             }
             if (!s.receive.push(frame)) ++s.dropped;
         }
     } catch (const std::exception& error) {
         emit owner->notice(QString::fromUtf8(error.what()));
     }
 }
};
Engine::Engine(QObject* parent):QObject(parent),audio_(new AudioWorker(shared_,this)),network_(new NetworkWorker(shared_,this)){
 audio_->moveToThread(&audioThread_);network_->moveToThread(&networkThread_);connect(&audioThread_,&QThread::finished,audio_,&QObject::deleteLater);connect(&networkThread_,&QThread::finished,network_,&QObject::deleteLater);audioThread_.start();networkThread_.start();
    dsp_ = std::jthread([this](std::stop_token stop) {
        auto filter = makeFilter("nlms");
        GccPhat estimator;
        std::deque<TimedFrame> local;
        struct Peer {
            ReferenceTimeline timeline;
            ReferenceSynchronizer synchronizer;
            CaptureClock clock;
            DriftResampler resampler;
            std::chrono::steady_clock::time_point last, lastClock{};
            unsigned missingCorrectedBlocks = 0;
            bool clockCoordinatesChanged = false;
            std::uint32_t firstClockSequence = 0;
        };
        std::map<std::uint64_t, Peer> remote;
        CaptureClock localClock;
        std::chrono::steady_clock::time_point lastLocalClock{};
        unsigned generation = 0;
        bool previousReady = false;
        bool previousBypass = false;
        bool previousAlignment = false;
        bool previousCorrection = false;
        std::int64_t lastLocalUs = 0;

        while (!stop.stop_requested()) {
            bool work = false;
            TimedFrame frame;
            const auto currentGeneration = shared_.generation.load();
            const bool ready = shared_.audioReady.load();
            const bool bypass = shared_.bypass.load();
            const bool experimentalAlignment = shared_.experimentalAlignment.load();
            const bool correction = shared_.clockCorrection.load() && !experimentalAlignment;
            if (currentGeneration != generation || ready != previousReady) {
                generation = currentGeneration;
                if (ready != previousReady) {
                    localClock = CaptureClock{};
                    lastLocalClock = {};
                }
                previousReady = ready;
                shared_.correctedPeers = 0;
                local.clear();
                remote.clear();
                filter->reset();
                lastLocalUs = 0;
                while (shared_.receive.pop(frame)) {}
            }
            if (bypass != previousBypass || experimentalAlignment != previousAlignment ||
                correction != previousCorrection) {
                previousBypass = bypass;
                previousAlignment = experimentalAlignment;
                previousCorrection = correction;
                filter->reset();
                for (auto& [id, peer] : remote) {
                    peer.synchronizer.missing();
                    peer.resampler.stop();
                    peer.missingCorrectedBlocks = 0;
                }
                shared_.correctedPeers = 0;
            }

            const auto steadyNow = std::chrono::steady_clock::now();
            for (auto it = remote.begin(); it != remote.end();) {
                if (steadyNow - it->second.last > 5s) it = remote.erase(it);
                else ++it;
            }
            while (shared_.receive.pop(frame)) {
                work = true;
                if (!shared_.joined || !ready) continue;
                if (!remote.contains(frame.session) && remote.size() >= 64) continue;
                auto& peer = remote[frame.session];
                peer.last = std::chrono::steady_clock::now();
                if (frame.clockOnly) {
                    const auto oldStream = peer.clock.stream();
                    if (peer.clock.observe(frame.clock)) {
                        peer.lastClock = peer.last;
                        if (oldStream != peer.clock.stream()) {
                            peer.clockCoordinatesChanged |= peer.resampler.active();
                            peer.resampler.reset();
                            peer.firstClockSequence = frame.sequence;
                            peer.missingCorrectedBlocks = 0;
                        }
                    }
                    continue;
                }
                peer.timeline.insert({frame.sequence, frame.timeUs, frame.samples});
                std::uint64_t index = 0;
                if (frame.sequence > peer.firstClockSequence &&
                    peer.clock.sampleIndexAt(frame.timeUs, index))
                    peer.resampler.insert(index, frame.samples);
            }
            while (shared_.capture.pop(frame)) {
                work = true;
                if (!ready) continue;
                // Reset timelines on a local timestamp discontinuity.
                if (lastLocalUs && frame.timeUs != lastLocalUs + 10000) {
                    local.clear();
                    remote.clear();
                    filter->reset();
                }
                lastLocalUs = frame.timeUs;
                if (frame.clock.stream != localClock.stream() ||
                    frame.clock.sampleIndex % CaptureClock::observationSamples == 0) {
                    if (localClock.observe(frame.clock))
                        lastLocalClock = std::chrono::steady_clock::now();
                }
                if (shared_.joined && !shared_.transmit.push(frame)) ++shared_.dropped;
                if (local.size() >= 16) {
                    local.clear();
                    remote.clear();
                    filter->reset();
                    ++shared_.dropped;
                }
                local.push_back(frame);
            }

            const bool localClockReady = localClock.locked() &&
                std::chrono::steady_clock::now() - lastLocalClock < 3s;
            shared_.captureClockLocked = localClockReady;
            shared_.captureRatePpm = localClockReady
                ? static_cast<int>(std::lround((localClock.rateHz()/sampleRate-1)*1e6)) : 0;

            // Fixed 40 ms lookahead remains. Rate correction is independent
            // of acoustic delay and cannot fix arbitrary initial UTC offsets.
            while (!local.empty() && nowUs() - local.front().timeUs >= 40000) {
                work = true;
                const auto input = local.front();
                local.pop_front();
                struct Candidate {
                    std::uint64_t id = 0;
                    Peer* peer = nullptr;
                    ReferenceTimeline::Frame frame{};
                    float energy = 0.f;
                    bool clockCorrected = false;
                };
                std::array<Candidate, 8> candidates{};
                std::array<Samples, 8> aligned{};
                std::array<Reference, 8> references{};
                std::size_t count = 0;
                bool coordinatesChanged = false;
                unsigned corrected = 0;
                for (auto& [id, peer] : remote) {
                    ReferenceTimeline::Frame candidate{};
                    // Drain the legacy timeline even while correcting rate,
                    // so an eventual fallback never consumes old packets.
                    const bool legacy = peer.timeline.takeFrame(input.timeUs - 3000, candidate);
                    coordinatesChanged |= peer.clockCoordinatesChanged;
                    peer.clockCoordinatesChanged = false;
                    if (count == candidates.size() || bypass || !shared_.joined) {
                        coordinatesChanged |= peer.synchronizer.missing();
                        coordinatesChanged |= peer.resampler.active();
                        peer.resampler.stop();
                        continue;
                    }

                    const double ratio = peer.clock.rateHz()/localClock.rateHz();
                    const bool canCorrect = correction && localClockReady && peer.clock.locked() &&
                        std::chrono::steady_clock::now() - peer.lastClock < 3s &&
                        DriftResampler::validRatio(ratio);
                    if (canCorrect) {
                        if (!peer.resampler.active() && legacy) {
                            std::uint64_t index = 0;
                            if (peer.clock.sampleIndexAt(candidate.timeUs, index) &&
                                peer.resampler.start(index, ratio)) {
                                coordinatesChanged = true;
                                peer.missingCorrectedBlocks = 0;
                            }
                        }
                        if (peer.resampler.active()) {
                            Samples resampled{};
                            if (peer.resampler.process(ratio, resampled)) {
                                peer.missingCorrectedBlocks = 0;
                                candidate.samples = resampled;
                                candidates[count++] = {id, &peer, candidate,
                                    ReferenceSynchronizer::meanSquare(resampled), true};
                                ++corrected;
                            } else if (++peer.missingCorrectedBlocks >= 10) {
                                // Reacquire after a prolonged gap; never silently
                                // substitute uncorrected audio mid-correction.
                                peer.resampler.stop();
                                coordinatesChanged = true;
                            }
                            continue;
                        }
                    }
                    if (peer.resampler.active()) {
                        peer.resampler.stop();
                        coordinatesChanged = true;
                    }
                    if (!legacy) {
                        coordinatesChanged |= peer.synchronizer.missing();
                        continue;
                    }
                    candidates[count++] = {id, &peer, candidate,
                        ReferenceSynchronizer::meanSquare(candidate.samples), false};
                }
                shared_.correctedPeers = corrected;

                std::size_t usable = 0;
                for (std::size_t i = 0; i < count; ++i) {
                    auto& candidate = candidates[i];
                    if (!experimentalAlignment || candidate.clockCorrected) {
                        aligned[usable] = candidate.frame.samples;
                        references[usable] = {candidate.id, &aligned[usable]};
                        ++usable;
                        continue;
                    }
                    float competingEnergy = 0.f;
                    for (std::size_t j = 0; j < count; ++j)
                        if (i != j) competingEnergy = std::max(competingEnergy, candidates[j].energy);

                    ReferenceTimeline::Frame next{};
                    const auto* lookahead = candidate.peer->timeline.nextContiguous(candidate.frame, next)
                        ? &next : nullptr;
                    const auto result = candidate.peer->synchronizer.process(estimator, input.samples,
                        candidate.frame, lookahead, competingEnergy, aligned[usable]);
                    coordinatesChanged |= result.coordinatesChanged;
                    if (result.available) {
                        references[usable] = {candidate.id, &aligned[usable]};
                        ++usable;
                    }
                }
                // A shifted reference invalidates the old FIR coordinate
                // system. Reset before using the changed reference, rather
                // than applying coefficients learned at the old offset.
                if (coordinatesChanged) filter->reset();
                ProcessedFrame output{input.timeUs, input.samples, {}};
                filter->process(input.samples, std::span(references.data(), usable), output.cleaned);
                if (!shared_.output.push(output)) ++shared_.dropped;
            }
            if (!work) std::this_thread::sleep_for(1ms);
        }
    });
}
Engine::~Engine(){QMetaObject::invokeMethod(network_,[this]{network_->stop();},Qt::BlockingQueuedConnection);QMetaObject::invokeMethod(audio_,[this]{audio_->stop();},Qt::BlockingQueuedConnection);dsp_.request_stop();dsp_.join();networkThread_.quit();audioThread_.quit();networkThread_.wait();audioThread_.wait();}
quint64 Engine::configureAudio(QAudioDevice input, QAudioDevice output, bool diagnostics) {
    const auto request = ++nextAudioRequest_;
    QMetaObject::invokeMethod(audio_, [this,input,output,request,diagnostics] {
        audio_->start(input,output,diagnostics);
        emit audioConfigured(request,shared_.audioReady.load());
    },Qt::QueuedConnection);
    return request;
}
void Engine::startComparison(QString path) {
    QMetaObject::invokeMethod(audio_, [this,path] { audio_->beginComparison(path); }, Qt::QueuedConnection);
}
void Engine::stopComparison() {
    QMetaObject::invokeMethod(audio_, [this] { audio_->finishComparison(); }, Qt::QueuedConnection);
}
void Engine::connectRoom(QString code){QMetaObject::invokeMethod(network_,[this,code]{network_->start(code);},Qt::QueuedConnection);}
void Engine::disconnectRoom(){QMetaObject::invokeMethod(network_,[this]{network_->stop();},Qt::QueuedConnection);}
}
