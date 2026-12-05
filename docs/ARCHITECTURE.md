# Architecture and roadmap

## Actual 0.1 implementation

One user-mode process: Qt main/UI thread; Qt audio worker thread (QAudioSource/QAudioSink); Qt network worker thread (QUdpSocket/AEAD); C++ std::jthread DSP loop. Preallocated SPSC queues connect capture->DSP, DSP->network, network->DSP, DSP->output. Capture and playback Qt APIs allocate and DSP timeline uses maps/deques; this is not a hard real-time design. Queue overflow increments diagnostics rather than blocking. Qt-specific code lives in app/platform, not the filter library.

Pipeline: capture 48 kHz 480 sample blocks; send raw block independently to peer room; buffer local frames until 40 ms after estimated capture start; choose nearest remote timestamp (nominal -3 ms, maximum mismatch 15 ms); apply gated NLMS or pass through; write processed PCM to external virtual cable. The timestamps are wall-clock estimates from delivered audio buffers, not hardware timestamps. There is no audio-clock drift compensation. Do not assume LAN synchronization from an NTP-synchronized system clock alone.

### Module contract

`IVoiceFilter::process(local, references, output)` processes one mono 480-sample Float32 block. Each reference includes a session ID and sample pointer, valid for the call only. Caller guarantees data alignment. Filter state is private to the DSP thread. `makeFilter` constructs implementations; the factory supports `nlms` and `passthrough`. A new algorithm is a new class implementing this interface and a factory registration; no changes required to crypto or Qt. `FilterConfig` holds the initial taps/learning rate/reference resource ceiling. `latencySamples()` exposes algorithm-only latency, excluding transport and I/O. Runtime GUI strategy swapping is not implemented; the bypass checkbox routes the current algorithm with no references. Future hot swapping must prepare and retire instances off the DSP thread and account for different latencies.

The NLMS algorithm has one 512-tap FIR per active reference, a normalized energy estimate, dominance gating and confidence-based cancellation gain. To avoid corrupting coefficients during double-talk in the test, the current algorithm stops adapting after 180 peer-dominant blocks (~1.8 seconds of eligible frames). It does not continuously adapt after that point. A more robust near-end detector, foreground/background filters and divergence/recalibration logic are necessary. Peer references can themselves contain desired speaker audio; the filter is a proof of concept, not reliable source separation. Removing a peer resets its filter state; short missing-frame events may reset it as well.

### Roadmap (not implemented)

1. Validate Qt Windows build, real audio and two-node LAN. Add loopback/virtual endpoint integration tests, precise latency measurement, cancellation A/B comparisons, unplug/recovery and multi-interface discovery. Correct lifecycle/error handling and audio-role restoration.
2. Replace approximate timing with hardware capture sample counters, per-peer jitter buffers, GCC-PHAT confidence gating, fractional delay and asynchronous sample rate correction. Extend the DSP interface family with `ISynchronizer`, `IReferenceSelector`, `IVoiceActivityDetector`, `IPostProcessor`. Add independent-clock, packet-loss and multiple-peer regression tests.
3. Improve cancellation with partitioned FFT adaptive FIR and conservative double-talk protection. Evaluate multichannel Wiener filtering, MVDR or DANSE for contaminated references. Benchmark attenuation, target preservation, overlap, CPU and latency; do not ship based only on synthetic signals. Use bounded/preallocated audio state, no allocation/locking in real-time loop, profile thread priorities (MMCSS on Windows).
4. Implement and sign a Windows WDK virtual microphone driver (Microsoft SysVAD sample as research starting point). Verify actual recording endpoint setup and uninstall restoration. Do not disable driver signature enforcement. Decide if Qt licensing and driver signing requirements are acceptable.
5. Podcast/studio local multichannel mode, preserving raw tracks and providing non-destructive processed tracks; later optional speaker-conditioned neural separation with consenting users and local-only voice embeddings, deletion/revocation. Use randomly generated persistent device/speaker IDs rather than MAC addresses. No biometric profiling or recordings are collected in current code.

## Initial engineering targets (not measured)

Long-term <30 ms extra latency, >=20 dB peer attenuation with minimal desired speech loss, no dedicated GPU, no account/cloud and no designated peer. Current implementation has 40 ms lookahead before output and has not demonstrated these targets in physical rooms.
