# Actual verification results

Environment: Linux, GCC 14.2, OpenSSL 3.5.7, CMake; eSpeak local TTS, SciPy resampling. Portable core configured `SRV_DESKTOP=OFF`, compiled Release, and passed CTest (`srv_core_tests`, 1/1). The test exercises bypass, zero-peer passthrough, NLMS on synthetic random noise, SPSC ordering under concurrent producer/consumer, authenticated round-trip, adjacent epoch, wrong key, tamper rejection and sequence replay rejection. The random-noise test is an idealized linear system, not a voice benchmark.

## Generated speech test

Two independent synthetic eSpeak voices, 24 seconds, 48 kHz mono PCM16. Local mixture = desired voice + peer voice passed through a fixed FIR path (96, 151, 277 sample delays with fixed gains) + low white noise. Reference contains the peer voice and local voice bleed. Both tracks share an ideal common clock. The test tool actually runs the compiled `srv_wav` on the generated recordings. The overlap error is measured against known desired speech; it includes desired-voice distortion as well as residual interference.

| Region | Error reduction vs unprocessed local microphone |
| --- | ---: |
| Peer only (after initial calibration) | 11.34 dB |
| Simultaneous active speech | 10.51 dB |
| Local only | 0.01 dB |

Local-only output level change: -0.001 dB. Positive error reduction means closer to the known clean local voice. The first continuously adapting version gave -3.75 dB error reduction during overlap (worse than input); the final prototype freezes adaptation after bounded calibration. This is a tradeoff, not proof of general robustness. See `speech_metrics.json` for numerical details. Re-run with other voices, independent clock offsets, room responses and real microphones before judging product viability.

Not verified: Qt desktop compilation; real LAN multicast/discovery; Windows device switching; WDK driver; Windows binaries; actual sound quality in real rooms; end-to-end latency, CPU consumption, scalability, or robustness to drift. The synthetic result is one controlled scenario, not a statistically representative performance claim.
