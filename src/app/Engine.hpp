#pragma once
#include "dsp/VoiceFilter.hpp"
#include "dsp/SpscQueue.hpp"
#include "dsp/algorithms/synchronization/CaptureClock.hpp"
#include "network/PeerClock.hpp"
#include <QObject>
#include <QThread>
#include <QAudioDevice>
#include <QString>
#include <atomic>
#include <memory>
#include <thread>
namespace srv {
struct TimedFrame {
    std::uint64_t session = 0;
    std::int64_t timeUs = 0;
    Samples samples{};
    std::uint32_t sequence = 0;
    ClockObservation clock{};
    ClockExchange exchange{};
    bool syncOnly = false;
};
struct ProcessedFrame {
    std::int64_t timeUs = 0;
    Samples raw{}, cleaned{};
};
struct Shared {
 SpscQueue<TimedFrame,128> capture, transmit, receive;
 SpscQueue<ProcessedFrame,128> output;
 std::atomic<bool> joined{false}, audioReady{false};
 std::atomic<int> peers{0};
 std::atomic<unsigned> invalid{0}, dropped{0};
 std::atomic<unsigned> generation{0};
 std::atomic<bool> bypass{false}, experimentalAlignment{false}, clockCorrection{false};
 std::atomic<unsigned> correctedPeers{0}, synchronizedPeers{0};
 std::atomic<int> bestPeerRttUs{0};
 std::atomic<bool> captureClockLocked{false};
 std::atomic<int> captureRatePpm{0};
};
class AudioWorker; class NetworkWorker;
class Engine final: public QObject {
 Q_OBJECT
 Shared shared_; QThread audioThread_,networkThread_;
 quint64 nextAudioRequest_=0;
 AudioWorker* audio_; NetworkWorker* network_; std::jthread dsp_;
public:
 explicit Engine(QObject* parent=nullptr); ~Engine() override;
 quint64 configureAudio(QAudioDevice input,QAudioDevice output, bool diagnostics = false, bool vbCable = false);
 void startComparison(QString path);
 void stopComparison();
 void connectRoom(QString code); void disconnectRoom();
 void setBypass(bool value){shared_.bypass.store(value);}
 void setExperimentalAlignment(bool enabled){shared_.experimentalAlignment.store(enabled);}
 void setClockCorrection(bool enabled){shared_.clockCorrection.store(enabled);}
 unsigned correctedPeers() const { return shared_.correctedPeers.load(); }
 unsigned synchronizedPeers() const { return shared_.synchronizedPeers.load(); }
 int bestPeerRttUs() const { return shared_.bestPeerRttUs.load(); }
 bool captureClockLocked() const { return shared_.captureClockLocked.load(); }
 int captureRatePpm() const { return shared_.captureRatePpm.load(); }
 bool joined() const{return shared_.joined.load();} bool audioReady()const{return shared_.audioReady.load();}
 int peers()const{return shared_.peers.load();} unsigned invalid()const{return shared_.invalid.load();} unsigned dropped()const{return shared_.dropped.load();}
signals:
 void notice(QString message);
 void audioConfigured(quint64 requestId, bool success);
 void comparisonState(bool recording, QString detail);
};
}
