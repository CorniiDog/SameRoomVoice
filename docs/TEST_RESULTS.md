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

## 2026-12-05 — reference-gap regression (fix/reference-gap-retention)

Source/test revision: `025751f0331f5a04b6800eb99649864a705a6e16`. Local source blobs verified against GitHub (VoiceFilter.cpp, VoiceFilter.hpp, core_tests.cpp). Portable Linux Release build; commands:

```sh
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
build/srv_tests
python tools/speech_test.py build/srv_wav out/speech
```

The commands above use portable example paths for the tested local build, which was configured with `SRV_DESKTOP=OFF`. CTest: 1/1 passed (0.23 s). Added deterministic checks for a 30 ms missing-reference gap, unchanged local output during the gap, cancellation during post-gap double-talk with adaptation prohibited, expiration beyond the 100 ms hold, new-peer replacement under capacity pressure, and explicit reset. The existing core tests also passed. Repeated the original eSpeak synthetic test: peer-only 11.34 dB, overlapping speech 10.51 dB, local-only level change -0.001 dB (unchanged to reported precision). These are ideal-clock synthetic results, not a live LAN packet-loss benchmark. The network reference matcher, crossfades on peer removal, Windows runtime and physical-microphone tests remain pending.

## 2026-12-05 — bounded reference timeline

Source/test commit `73bcb45afede23baeaf7d92db42ba4b814680743`. Linux portable Release build (`SRV_DESKTOP=OFF`): `cmake --build build --parallel 2`, `ctest --test-dir build --output-on-failure`, and `build/srv_tests`. CTest 1/1 passed (0.19 s). New deterministic cases exercise out-of-order insertion, duplicate timestamp/sequence rejection, one-time consumption, late arrival after a missing deadline, heartbeat-induced sequence gaps, half-open window boundaries, bounded overflow, and nonmonotonic target rejection. All existing core checks passed. Remote source blob IDs match the locally tested timeline and test sources; the Qt integration was edited but not compiled. Live LAN, independent clocks, and Windows validation remain pending. The earlier eSpeak benchmark was not rerun for this scheduling-only change.

## 2026-12-05 — native audio development

Local GCC C++20 checks passed for PCM32 conversion (extrema, half scale, near full scale, tiny values, NaN/infinity) and the PCM ring regression (20,000 randomized operations). The WaveRT preparation failed initially on the upstream UTF-16 INX; BOM-aware handling fixed that and the overlay was successfully prepared on Actions run 47567826606. WDK restore and the upstream utility/filter libraries built, but the main driver target stopped at TRK0005 (stampinf.exe not found). Added explicit WDK tool discovery and StampInfToolPath; revalidation pending. Installer syntax validation now uses inert placeholder files and a compile-only guard that rejects installation. No signed driver, installation, endpoint operation, or physical microphone test is established by these checks.

### Windows CI run 47568394602 (b064d6d)

Desktop job completed successfully: Inno compiler-only fixture, MSVC Qt app and SetupAPI helper, CTest 3/3 (core, PCM ring and PCM conversion), and artifact upload. Native job failed: StampInf succeeded but DPVerifier tried x86\\InfVerif.dll (0x8007007E), and minwavertstream.cpp introduced user CRT header macro conflicts (C4083/C4005 under /WX). Change the MSBuild host to amd64 and compile the PCM ring using WDK LONG/SIZE_T without user CRT includes. No warning suppression or INF validation bypass. Native build and runtime validation remain pending.

### Native driver compile success — 2026-12-05

Actions run 47570983388 job 145833495530: amd64 MSBuild, WDK 10.0.28000.3231, INF validation, link and package build completed, 0 warnings and 0 errors. SameRoomVoiceAudio.sys was produced. No kernel load, audio endpoint or native installation test was performed. Later source adds default-role journaling, same-package repair/app upgrade, and an Inno lifecycle fixture; their verification is pending.

## 2026-12-05 — Windows build #1

Main commit d016b1ce61407274300afa1631b5639a52cb84ea; [GitHub Actions run 47561208923](https://github.com/CorniiDog/SameRoomVoice/actions/runs/47561208923). MSVC x64 Qt desktop/core compilation, Windows CTest 1/1 (0.35 s), packaging and artifact upload succeeded. Clean-machine startup, physical audio devices, virtual cable and LAN behavior have not been tested. This result applies to the original main revision only.

## 2026-12-05 — standalone delay estimation, tracking and fractional alignment

Portable regression suite passed. Tested source blobs match the uploaded modules and tests. GCC-PHAT covers positive and negative delays, noise, inverted polarity, fractional estimates and invalid/ambiguous inputs. Delay tracking covers dominance gating, consistent-observation lock, bounded update, outlier rejection and expiry. Fractional alignment covers integer and signed fractional shifts, missing neighbors and invalid inputs without partial output. The tracker/aligner tests are in tests/core_tests.cpp (commit 97a35315). No live-pipeline integration is claimed.

Reproduce the generated-speech probe with the original fixture:

```sh
cmake -S . -B build -DSRV_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python tools/speech_test.py build/srv_wav out/speech
build/srv_alignment_probe out/speech/03_local_mixed.wav out/speech/04_peer_reference.wav out/speech/01_local_clean.wav out/speech/02_peer_clean.wav
```

In the controlled 24-second fixture, the tracker held a lock within two samples of the known 96-sample path for 597 of 835 peer-only frames, with no incorrect locked estimates in that region. The result does not prove correct speaker identity in a real room, and does not measure improved live cancellation. This probe is a diagnostic, not a release gate.

## Combined stack

PR #2 isolated tests and human-readable conventions are preserved. The streaming alignment integration has a new deterministic test covering both signed shifts, contiguous neighbors, missing-frame resets and timeline lookahead. Combined CI validation pending; no physical speech or driver-runtime result claimed.

### Combined streaming alignment regression

The standalone Windows PR #2 build (run 47572615148) compiled and passed CTest 1/1; artifact uploaded. The streaming integration test passed locally under GCC C++20 -O2 -Wall -Wextra -Wpedantic -Werror; GCC-PHAT, DelayTracker, FractionalAligner, ReferenceSynchronizer, ReferenceTimeline and the test source blobs matched the tested copies. In a diagnostic on the existing 24-second eSpeak fixture with ideal contiguous frame timing, passing all frames through ReferenceSynchronizer then resetting NLMS on coordinate changes yielded 3.08 dB peer-only error reduction, -3.99 dB simultaneous-speech error reduction, and approximately 0 dB local-only level change. Baseline results using the same quantized WAV stems: 11.34 dB peer-only and 10.51 dB overlap. 1463/2400 frames were locked; 13 coordinate changes. This is a regression, not evidence of improved speech isolation. The GUI therefore exposes alignment as an opt-in diagnostic, preserving unshifted baseline cancellation by default. Neither synthetic measurement establishes physical-room quality.

## Combined main build #24 (2026-12-05)

Commit `6a12313c1f4ce9ae93e78ac474cbe3c81c0cd63b`, [run 47574059474](https://github.com/CorniiDog/SameRoomVoice/actions/runs/47574059474): all three jobs succeeded. Windows CTest 5/5; actual Inno installer lifecycle with an inert helper (clean install, app upgrade, repair, startup opt-out, uninstall) passed. WDK compile/INF validation passed. Test signing succeeded for SYS, CAT, app, helper, uninstaller and installer. VM-only artifact 15955608119 (24,696,557 bytes) uploaded. Real native kernel installation and audio remain untested.

### CI performance baseline

The desktop job logged a Qt cache hit but zero restored vcpkg binary packages; OpenSSL 3.6.5 alone required approximately 14 minutes. The WDK build logged 16.01 seconds of MSBuild time after package restoration. Added vcpkg binary caching, exact SDK/WDK package caches, signing-job WDK reuse with a cold-cache fallback, and restricted signing to main/manual runs. No test gates removed. First cache-populating run and subsequent warm-run timing are pending; caches may be evicted or invalidated by toolchain changes.
