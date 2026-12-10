# AGENTS.md — SameRoomVoice engineering instructions

These instructions apply to the entire repository. Read this file, the README, and the relevant design documents before modifying code. The checklist is the living engineering backlog, not a claim that the product is finished.

## 1. Product mission and non-negotiable requirements

**Owner decision: validate working product before spending approximately $300 on signing. Native Windows testing must preserve Secure Boot, TPM and normal security policy. Provide explicit driverless diagnostics using the real live capture/network/DSP pipeline, opt-in bounded local A/B recordings and no output endpoint or default changes. Never market diagnostic mode as a working virtual microphone. Native driver review and Microsoft release signing remain required for the final product.**

**Owner decision (2026-12-07): publish one normal Windows installer (SameRoomVoice-Windows-x64), default to VB-CABLE, and defer experimental native driver work.** Keep native source and explicitly dispatched lab workflows for later; never include a test-signed kernel driver in the normal package. Hide native option unless verified native endpoints exist. Guided VB-CABLE install is consent-based, verifies the official archive and publisher, uses normal UAC, and never changes security settings or forces reboot. The per-user installer must register a working Windows uninstaller, remove app files, settings and owned startup registration, and provide an optional VB-CABLE removal checkbox: checked only when a verified device identity was observed after installation from a known missing state, unchecked for pre-existing or uncertain installations. User may override; removal uses official vendor setup, never forced driver deletion. Silent uninstall must preserve VB-CABLE. Verify install, repair and uninstall with the actual desktop installer in CI; interactive driver lifecycle remains a separate real Windows acceptance gate.

SameRoomVoice (SRV) is a Windows-first cooperative microphone isolation utility. People in the same physical room should be able to use separate PCs and voice applications without transmitting duplicate voices. Each node captures its own microphone, shares raw reference audio over an authenticated encrypted LAN multicast room, suppresses unwanted nearby speakers, and exposes cleaned audio through a virtual microphone.

- No account, cloud service, mandatory internet access, central server, host, leader election, approval flow, or authoritative membership list.
- All nodes are equal. The room code defines participation. A user can connect even when nobody else is online; peers can appear and disappear at any time.
- Heartbeats are periodic connectionless multicasts; no acknowledgement or per-peer handshake is required. Keep discovering while connected. No arbitrary room participant cap; bounded implementation resources and selective processing are necessary and must be documented.
- Discovery, heartbeats, audio and control payloads must be encrypted and authenticated from the first packet. Never add plaintext discovery as a convenience or silently downgrade encryption.
- The virtual microphone must remain usable with zero peers, network loss, manual room disconnect, or an unavailable reference. Preserve local speech and favor safe passthrough over corrupt audio.
- The user interface is a small Windows system-tray utility, not a dashboard. Connect/Disconnect controls room participation; zero peers and authentication/time warnings are informational and nonblocking. No extra proceed/confirmation button for absent peers.
- The installer must enable application launch at Windows user sign-in by default, with an opt-out checkbox. Launch in the system tray without opening a window. Starting the app and joining a saved room are separate: auto-join is checked by default for new settings (owner decision below), honors stored opt-outs, and requires a configured saved room and ready audio. Do not claim pre-login boot functionality.
- Audio setup must detect whether SRV's recording endpoint is the system default. Auto configure uses the appropriate existing physical mic; Configure manually opens a dropdown and Select button for choosing the physical mic. Both configure the SRV endpoint for eConsole, eMultimedia and eCommunications. Never capture the SRV virtual mic as its own source.
- Prefer a single multithreaded C++20 user-mode application, not several cooperating application processes. The signed OS audio driver is a separate platform component, not another SRV application process.
- Future podcast/studio and optional offline learned-speaker suppression must reuse the core engine without burdening the initial gaming application.

## 2. Current baseline — prototype, not production

At the initial v0.1 import:
- Portable C++ DSP/crypto/queue tests passed on Linux. Synthetic two-speaker eSpeak test measured 11.34 dB peer-only and 10.51 dB overlap error reduction, with -0.001 dB local-only level change. These are historical controlled results, not physical-room performance or proof of the current revision.
- Qt tray, networking, audio setup, DPAPI and sign-in startup are implemented but require Windows runtime validation.
- Windows CI build #1 succeeded on main commit d016b1c ([run 47561208923](https://github.com/CorniiDog/SameRoomVoice/actions/runs/47561208923)): MSVC/Qt compilation, CTest 1/1, packaging and artifact upload passed. This does not validate later revisions or runtime behavior.
- Historical builds use an external cable; this is no longer an acceptable product dependency. Native PCM transport is implemented and tested; the WDK endpoint and signing are pending.
- NLMS uses bounded peer-dominant calibration. Approximate wall-clock alignment and a 40 ms lookahead are temporary; no true hardware clock correction or robust simultaneous-speaker separation is implemented. GCC-PHAT, delay tracking and fractional interpolation are available through an experimental A/B toggle, disabled by default after a generated-speech overlap regression.
- OpenSSL is the actual crypto dependency; the current protocol uses scrypt, HMAC-SHA256 epoch derivation and ChaCha20-Poly1305, not the earlier proposed Argon2id/HKDF/libsodium stack. Do not change the protocol or dependencies incidentally.
- Qt and timeline containers currently allocate in audio paths. The application is not yet hard real-time. Existing resource guards include 8 filter references, 64 buffered streams, and 1024 recent sessions; these are not product-level membership limits.

Read the actual source and CI logs to establish the current state. If this section becomes stale, update it along with the checklist and design docs.

## 3. Repository structure and dependency boundaries

Current layout:

```text
CMakeLists.txt                  Build targets and dependency configuration
vcpkg.json                      Native dependency manifest
src/
  app/                          Qt entry point, tray, engine orchestration and workers
    main.cpp
    Engine.hpp / Engine.cpp
    Tray.hpp / Tray.cpp
  dsp/                          Portable audio algorithms and SPSC queue
    VoiceFilter.hpp / VoiceFilter.cpp
    SpscQueue.hpp
  protocol/                     Room credential, encryption, packet and replay logic
    RoomCipher.hpp / RoomCipher.cpp
  platform/                     Windows endpoint, DPAPI and startup integration
    WindowsSetup.hpp / WindowsSetup.cpp
resources/                      QSS, Qt resources and future icons
tests/                          Portable automated tests
tools/                          WAV CLI, speech test and Windows packaging
docs/                           Architecture, wire protocol, test reports
.github/workflows/              Windows build and artifact workflow
```

As complexity grows, refactor by responsibility rather than continuing to expand Engine.cpp or VoiceFilter.cpp. Introduce these folders only as real implementations require them:

```text
src/
  core/                         Application coordination; subsystem contracts
  audio/                        Capture/output interfaces, frames, device lifecycle
  dsp/
    interfaces/                 IVoiceFilter, ISynchronizer, IReferenceSelector,
                                IVoiceActivityDetector, IPostProcessor
    pipeline/                   Pipeline orchestration and factories
    algorithms/
      cancellation/             nlms/, passthrough/, pbfdaf/, wiener/
      synchronization/          gcc_phat/, adaptive_resampler/
      detection/                voice_activity/, double_talk/
      postprocessing/           residual_suppression/, limiter/
    types/                      Shared DSP contracts
    utilities/                  Signal math, FFT, bounded buffers
  network/                      Multicast, peer registry, heartbeat, jitter buffers
  protocol/                     Versioned packet encoding/decoding
  crypto/                       Key derivation, AEAD, replay protection
  config/                       Settings and protected credential persistence
  platform/windows/             OS-specific adapters
  gui/                          Qt tray, dialogs, widgets and controllers
drivers/windows/virtual_microphone/
tests/{unit,integration,dsp,network,security}/
benchmarks/{dsp,network,latency}/
packaging/windows/
```

Native driver source belongs under `drivers/windows/virtual_microphone/`; portable driver tests belong under `tests/driver/`. The layout above is a target, not an instruction to create empty directories or placeholder classes. Preserve working behavior and build targets during incremental moves; update includes, CMake and docs together.

Dependency rules:
- DSP and protocol/crypto core must compile and test without Qt, Windows, GUI, a microphone or a network.
- Qt Widgets and QSS own the UI. Do not embed application logic into styles or make DSP depend on QObject.
- OS-specific APIs belong in platform adapters. The core interacts through narrow interfaces and ordinary value types.
- Network transport must not call GUI or specific cancellation implementations. The GUI sends commands to the controller and receives status snapshots; it must not mutate live DSP state.
- Keep CMake targets explicit. Current targets: srv_core, srv_tests, srv_wav, SameRoomVoice. Split into srv_dsp, srv_audio, srv_network, srv_protocol, srv_crypto, srv_platform_windows and srv_gui when useful, not merely for naming.
- Use C++20, RAII, explicit ownership, const correctness, std::span, scoped enums, fixed-width wire types and composition over inheritance. Avoid global mutable state, unnecessary frameworks, needless dynamic allocation, gratuitous abstractions and unrelated refactors. Keep public APIs small and document non-obvious invariants.

### Human-readable engineering conventions

A human engineer must be able to navigate, understand, debug and modify the project without an AI agent. Optimize for maintainability, not minimum line count.

- Use subsystem folders, descriptive filenames, and clear names for functions, variables and types. Prefer established DSP/network terminology; explain project-specific abbreviations and units.
- One principal responsibility per class/module. Keep public contracts in headers and substantial implementations in matching .cpp files. Small templates, inline helpers and genuinely compact algorithms may stay header-only. Split large files at meaningful responsibility boundaries, not at arbitrary line counts.
- Use consistent four-space indentation, one statement per line, braces for control flow, readable parameter and initializer lists, and sensible whitespace. Prefer approximately 100–120 columns where practical; do not compress code onto a single line. Apply formatting to touched code and migrate existing compact prototype code in focused, behavior-preserving changes.
- Organize declarations by purpose; distinguish public API, private state, and internal helpers. Include the headers directly required by each file. Avoid transitive include reliance and circular dependencies.
- Keep timing units explicit in identifiers (timeUs, delaySamples, rateHz), document coordinate/sign conventions, and name nontrivial thresholds as constants or configuration values. Explain why a constraint exists, not just what a line of code does.
- Use readable test names grouped by subsystem. As the regression suite grows, move the monolithic core_tests.cpp cases to focused test translation units and keep a small runner. Keep build commands, test fixtures and output interpretation discoverable.
- Keep the directory map in README and AGENTS.md current. Do not add empty architecture scaffolding or duplicate wrappers. Prefer incremental, reviewable refactors with tests over a big-bang rewrite.
- Introduce a repository-owned formatting configuration and apply it incrementally. Keep formatting-only changes separate from behavioral changes where practical so reviewers can inspect the functional diff.
- Review every new file for human readability, module boundaries, clear error handling, and documented invariants before requesting a merge.

## 4. Threading and real-time rules

The current model is one process with a Qt UI thread, Qt audio worker, Qt network worker and native C++ DSP worker. Dedicated capture/output or maintenance threads may be added only when justified by profiling.

- Use std::jthread and stop_token for native worker ownership and cancellation; Qt objects and event-driven sockets/audio must be used on their owning thread.
- Use preallocated SPSC queues for one-producer/one-consumer audio paths. Never accidentally attach another producer or consumer. Define ownership and overflow/underflow behavior; expose counters rather than blocking.
- No blocking network operations, disk I/O, synchronous logging, contended locks, heap allocation, object destruction or expensive initialization in the eventual real-time DSP callback. Move work outside it and eliminate existing allocations incrementally.
- DSP filter state belongs to its processing thread. Transfer configuration through safe snapshots or commands. Prepare new algorithms off-thread, swap at block boundaries, retire old objects off-thread, and handle algorithm latency changes without audible discontinuities.
- Document startup/shutdown ordering, stop/join semantics, queue lifetimes and recovery. Avoid detached threads. Test sleep/resume, reconfiguration, unplugging and repeated reconnects.
- Use monotonic clocks for local deadlines, heartbeat expiry and retry intervals. Unix UTC time is only for cryptographic epochs in the current live protocol. Peer timing maps monotonic domains using encrypted four-timestamp probes at approximately 1 Hz; never modify OS clocks. UTC admission tolerates ±24 hourly epochs (approximately ±24 hours, quantized to UTC hours); fresh monotonic peer challenges and audio-age checks are independent. Beyond that range authentication is rejected.
- Target stable deadlines under gaming CPU load. Measure before adding thread pools, SIMD or elevated priority. Use Windows MMCSS appropriately when validated; do not use arbitrary real-time priority.

## 5. Audio processing and replaceable algorithms

Initial operating format: 48 kHz mono, 480 samples / 10 ms frame, Float32 internally, PCM16 on the wire. Support other physical endpoint formats through explicit conversion/resampling rather than assuming hardware format. Validate frame size, channels, sample rate, timestamps and finite samples.

Desired pipeline:
1. Capture raw local audio and distribute the unprocessed reference (never rebroadcast cooperatively filtered output).
2. Authenticate incoming packets and reconstruct per-peer timelines with bounded jitter buffering.
3. Estimate sampling-rate offsets and compensate via asynchronous resampling.
4. Estimate acoustic/capture delay and fractional alignment (GCC-PHAT is a candidate).
5. Detect local/remote activity, confidence and double-talk; choose relevant references.
6. Estimate/subtract interfering voices with the selected modular cancellation algorithm.
7. Apply conservative residual suppression and output conditioning.
8. Deliver continuous audio to the virtual recording endpoint; gracefully bypass when confidence or references are insufficient.

Current filter contract: IVoiceFilter::process(local, references, output), reset(), name(), latencySamples(), constructed by makeFilter(). Reference views are valid for the call only. Caller provides aligned frames. Maintain a testable block-based API; do not couple filters to devices or networking.

For new algorithms:
- Implement a separate strategy and factory registration, with its own config, unit tests and benchmarks. Keep passthrough available. Prefer statically compiled modules until a versioned plugin ABI is justified.
- NLMS is the baseline; improve adaptation safety and compare against it before changing defaults. Remote mics also contain desired speech: blindly subtracting the reference can cancel the primary speaker.
- Investigate PBFDAF for efficient long FIRs, multichannel Wiener filtering (MWF) and MVDR/DANSE for contaminated references. Treat these as research candidates, not guaranteed improvements.
- Never hide target-voice distortion behind impressive interference attenuation. Compare against known clean target audio, include simultaneous speech, local-only speech, remote-only speech and unaligned references.
- Separate network clock synchronization from microphone hardware clock synchronization. A synchronized system clock is insufficient for sample-level alignment.
- On late/lost peer audio, bypass or smoothly reduce its contribution; do not replay stale speech or reset all filters unnecessarily. Keep resource use bounded and select by acoustic relevance/confidence, not arbitrary participant order.

Long-term engineering goals (not current guarantees): <30 ms additional end-to-end latency, >=20 dB unwanted-voice attenuation, <1 dB desired-voice level loss with low distortion, no dedicated GPU. Measure percentiles, CPU, dropouts and quality under realistic load. Current 40 ms lookahead alone exceeds the latency target.

## 6. Networking, security and privacy

Read docs/PROTOCOL.md before touching the wire format. Preserve compatibility within a protocol version; intentionally version incompatible changes and provide test vectors.

- Current room code: 128 random bits encoded as 32 hexadecimal characters. Use cryptographic RNG, not short PINs or predictable user-chosen codes. Room secrets are credentials; never log, commit, upload, or include them in telemetry/crash reports.
- Current transport: IPv4 multicast 239.192.X.Y, UDP port 45862, TTL 1, approximately 1-second heartbeat and 5-second peer expiry. No required acknowledgements. Support automatic retry and discovery.
- Use OpenSSL library primitives, not homemade encryption. Current scrypt/HMAC/ChaCha20-Poly1305 construction needs security review before production. All application payloads, including discovery/heartbeats, are authenticated encrypted; minimal clear routing/framing metadata is expected and must be authenticated where applicable.
- Enforce nonce uniqueness across sender sessions, packet sequences, restarts and epoch changes. Prevent counter wrap and reuse; retain replay protection without enabling unbounded peer state. Validate lengths and bounds, reject tampered/malformed/expired/duplicate packets before using contents. Do not treat unauthenticated packets as discovered peers.
- One-hour UTC epochs with an inclusive ±24-epoch admission window (approximately ±24 hours) are current choices. A coarse authenticated request must not establish live membership; use fresh targeted responses and mapped audio age plus the sequence floor. Do not claim persistent replay resistance. Clock warnings must distinguish no authenticated peers from definite errors wherever evidence allows. Wrong room code and a badly wrong clock may be indistinguishable. Time-based rotation alone is not forward secrecy.
- Authenticated room members can receive raw mic audio and, with the shared group secret, can forge group traffic. Do not claim individual identity or authorization without implementing it. Keep the trusted-LAN boundary explicit.
- Use OS-protected credentials (DPAPI on Windows); never fall back to plaintext without explicit design approval. Use random persistent device UUIDs, not MAC addresses, for future durable device identity. Distinguish device IDs and random session IDs.
- Clearly disclose that raw mic sharing continues while connected even if Discord is muted. Disconnect/exit must stop transmission. No raw audio persistence, cloud upload, or background voice enrollment by default. Test that disconnected devices do not send microphone packets.
- No automatic public firewall exposure, global firewall disablement, unsigned-driver workarounds or collection of unrelated network/device data. Stay LAN-local.

## 7. UI and Windows integration

- Qt 6 Widgets, QSystemTrayIcon, dialogs, QSettings and QSS. Keep visual styling in resources; no UI framework rewrite without approval.
- Primary panel: masked room code, Connect/Disconnect, concise connected/peer count state, nonblocking warnings, audio setup, startup setting. Close to tray; explicit Exit ends sharing. Keep advanced settings and diagnostics out of the main panel.
- Connected means local multicast membership established, not that a peer is online. Never block connection on zero peers. Show local audio errors separately.
- Audio auto-configuration must preserve the physical source before changing defaults. Manual Select in native mode must assign all three Windows recording roles. Require a verified native SRV playback/recording pair or explicitly selected verified base VB-CABLE pair; never route to speakers or recursively capture either supported virtual output. Only native mode changes recording defaults.
- Verify endpoint changes. PolicyConfig is currently an unofficial Windows interface; maintain a supported manual Sound settings fallback. Discord/OBS may override Windows defaults.
- On exit, uninstall, failure, or user-initiated device changes, avoid leaving the user's microphone unusable. Restore previous defaults only when appropriate; do not overwrite subsequent manual choices.
- Deliver the native, properly signed WDK virtual audio endpoint as P0. Do not distribute third-party cable binaries without license permission or disable signature enforcement.

### Installation and removal contract (owner requirement)

Any installed SameRoomVoice component must have a supported removal path. The native Windows product must include a versioned installer and uninstaller; a ZIP containing loose files or a manual driver-install script alone is not a normal release.

- Package the signed native driver, application, required runtime libraries and licenses together. Use a standard Windows installer technology with Apps & Features / Installed apps registration and an identifiable publisher, version and uninstall command. No third-party virtual cable.
- Request elevation only for installation, removal, or servicing operations that actually require it; the application itself runs as the signed-in user. Never weaken the user's normal host security. A disposable development VM may be explicitly configured by its operator for Microsoft's documented test-signing process; SRV never changes BCD, Secure Boot, HVCI, or security configuration.
- Validate Windows version, architecture, free space, signature and prerequisite requirements before modifying the system. Install or update only SRV-owned files, device instances, driver packages, registry keys and startup entries.
- Make installation, repair, upgrade and uninstall idempotent and recoverable. Record completed installation steps, roll back partial failures, handle locked files and pending reboot transparently, and preserve the previous working version where practical.
- Record previous default recording endpoints independently for console, multimedia and communications roles before changing them. On removal or failed setup, restore only roles still pointing at our endpoint, and only to still-valid prior endpoints. If restoration is unavailable, give the user a clear supported manual recovery path. Never overwrite a user's later manual choice.
- Stop SRV audio/network workers and release handles before servicing the driver. Remove the owned virtual capture/render device instances and driver package through supported Windows mechanisms. Never delete unrelated drivers or force-remove packages used by another product. Verify the endpoints are gone or report that a reboot is required.
- The default installation registers a machine-wide Windows Run entry for sign-in launch, with an optional unchecked-by-user installer task. Use the installed executable with --startup; uninstall removes the owned entry. Users may also disable launch in Windows Startup Apps. The app's separate room auto-join setting must not modify the installer-owned startup entry.
- Remove our application binaries, shortcuts, uninstall registration, auto-start configuration and any SRV-created firewall rule. Offer a clear choice to retain or remove user settings and protected room credentials; default to removing credentials when requested to remove user data. No residual microphone transmission or background service after uninstall.
- Support signed clean install, upgrade, repair, rollback and uninstall on a clean Windows VM, then repeat on physical Windows systems. Include negative tests (permission denial, interrupted install, missing endpoint, locked driver, repeated install/uninstall, changed default device). Record evidence before marking the installer or uninstaller complete.

Installer source belongs in `packaging/windows/`; see its README for build inputs, safety gates, recovery limits and VM acceptance tests. Never package the current cable-dependent prototype as the native product.

## 8. Build, test and verification

### CI efficiency

Cache compiled vcpkg binary packages by triplet, manifest, vcpkg revision and runner image; vcpkg's own ABI checks remain authoritative. Cache the exact pinned SDK and WDK packages separately, and reuse the WDK cache in the signing job. Cold-cache restores must work. Do not cache compiled project/driver outputs, signing keys or signed payloads. Development CI issues a fresh nonexportable self-signed certificate with ten-year validity and deletes the private key after signing. Never persist a PFX or treat the test certificate as a Microsoft release signature. Artifact retention remains independent of certificate validity. PRs and regular main builds run desktop compile, portable tests and the actual per-user desktop installer lifecycle. Native WDK compile, native fixture and development packaging are manual main dispatch with native_lab enabled; native VM validation is manual. Keep workflow path filters and concurrency cancellation. For trusted main runs, prune only explicitly managed artifacts from completed runs of the same workflow before building; preserve the latest successful main installer until its replacement is uploaded. After successful packaging, delete consumed intermediate artifacts and the superseded installer. Failed runs retain inputs for retries for one day; the next main run prunes them. Never delete dependency caches, logs, unrelated artifacts, or active-run inputs. PRs receive no artifact deletion permissions or uploads. The cleanup policy has deterministic tests and must run before any deletion. Record measured cold/warm timings; do not claim a speedup before a warm run completes.

Portable core (with CMake, C++20 compiler and OpenSSL development libraries):

```sh
cmake -S . -B build -DSRV_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build --build-config Release --output-on-failure
python tools/speech_test.py ./build/srv_wav out/speech
```

The speech test requires eSpeak, NumPy and SciPy; on Windows use the appropriate Release executable path. Do not commit large generated audio recordings or build artifacts. Retain scripts, small fixtures, metrics and reproducible seeds; never use real private microphone recordings as fixtures without explicit consent.

Windows x64: Visual Studio 2022 C++ tools, Qt 6.8 MSVC x64 with Multimedia, CMake and vcpkg/OpenSSL. Use tools/build-windows.ps1 with -QtDir and VCPKG_ROOT or the Windows x64 GitHub Actions workflow. The workflow runs CTest and packages a ZIP with runtime dependencies. Review README for details.

Verification expectations:
- Run the relevant build/tests after code changes. If environment limitations prevent this, explicitly record what was not run and why.
- Add focused tests for bugs and each new algorithm. Do not delete or weaken tests to force green CI. A successful compile is not a physical audio test.
- Inspect actual Actions job logs and artifacts. Validate Windows package on a clean machine without the SDK; record commit SHA and runner configuration with measurements.
- Test silence, clipping, NaN/invalid input, malformed packets, incorrect keys, replay, rollover, clock jumps, lost/reordered packets, peer join/leave, device switching, no peers, network loss, overlap and drift.
- Benchmark multiple speakers, room responses and gains; report target distortion as well as cancellation, realistic latency, CPU, memory and dropped frames. Compare with passthrough and previous versions.
- Preserve the owner-selected public repository visibility. Use existing CI caching, cancellation, 30-minute timeout and seven-day final installer retention (one-day intermediate retention). Avoid unnecessary builds for docs-only changes, extra paid runners or billing changes without owner approval. Never commit credentials, local absolute paths, or dependency binaries.

## 9. Living implementation checklist

Legend: [x] = implemented or verified to the extent explicitly described; [ ] = pending or not yet verified. Partial implementations remain unchecked for the full acceptance criterion. P0 is required for a credible usable prototype, P1 for quality/reliability, P2 for production, P3 for optional expansion. Agents should tackle the highest-priority applicable item, not expand scope gratuitously.

### Baseline — completed to prototype extent
- [x] C++20/CMake portable core, Qt desktop source, vcpkg manifest.
- [x] IVoiceFilter strategy contract, NLMS and passthrough factory.
- [x] SPSC queue implementation and portable tests.
- [x] Authenticated encrypted packet round-trip, wrong-key/tamper/epoch/replay unit tests.
- [x] Synthetic two-voice TTS test and WAV filtering CLI.
- [x] Initial hostless UDP multicast, encrypted heartbeat and peer expiry implementation (live verification pending).
- [x] Initial tray, Connect/Disconnect, nonblocking no-peer warning and audio setup implementation (Windows verification pending).
- [x] Initial Windows DPAPI and sign-in auto-connect implementation (runtime verification pending).
- [x] Initial Windows x64 CI and artifact packaging configuration (first main build passed).

### P0 — build and functional Windows prototype
- [ ] Deliver our own signed native Windows recording endpoint and internal audio transport; no VB-CABLE dependency. See driver-specific checklist.
  - [x] Portable normalized-float to PCM32 conversion: extrema, half scale, near full scale, tiny values, NaN and infinity passed local GCC C++20 tests (2026-12-05).
  - [x] Portable PCM32 transport with deterministic bit-exact, overflow, underrun and reset tests; 20,000 randomized operations passed.
  - [ ] WDK/PortCls WaveRT miniports, INF, endpoint identity, signing, native app routing and physical Windows verification.
    - [x] WDK x64 build of pinned WaveRT overlay, INF validation and linker succeeded with 0 warnings/errors (run 47570983388, job 145833495530).
    - [ ] Validate actual stream lifecycle, protected-content handling and DMA freshness in isolated Windows VM. Never release the compile-only driver.
    - [ ] Validate native endpoint discovery and actual default switching in a Windows VM. Source implements stream-start acknowledgement, per-user journal, conditional startup reactivation and exit/failure/uninstall restoration; COM/runtime acceptance pending.
  - [ ] Deliver versioned Windows installer and uninstaller as part of the same signed distribution; verify clean install, upgrade, repair, failed-install rollback, complete removal and default-endpoint restoration.
    - [x] Windows CI run 47568394602: app and SetupAPI helper compile, CTest 3/3, installer syntax passes.
    - [x] Combined main run 47574059474: Windows installer fixture clean install, app upgrade, repair, startup opt-out and uninstall passed; CTest 5/5. Native kernel installation remains unverified.
    - [x] Combined main run 47574059474: ephemeral development signing and installer/uninstaller packaging passed; VM-only artifact 15955608119. No Microsoft release signature or native kernel load established.
    - [ ] Execute native VM smoke test using test-signed package. Hosted CI exercises inert fixture, not kernel installation.
    - [ ] Driver-changing in-place upgrade with recovery. Current source supports same-driver app upgrade/repair and clean uninstall/reinstall for a changed driver.
    - [ ] Verify default-enabled sign-in launch (tray-only), opt-out, separately configurable room auto-join, and uninstall removal of startup registration.
  - [ ] Validate transparent 48 kHz PCM path with no driver effects, avoid local PCM16 conversion, and measure raw quality and end-to-end latency.
- [x] Compile initial Qt desktop and core with MSVC x64 (run 47561208923, main d016b1c); repeat for later revisions.
- [ ] Verify CTest on Windows and downloadable ZIP with required Qt/OpenSSL runtime DLLs and plugins.
  - [x] Initial main Windows CTest 1/1 and artifact packaging/upload succeeded (artifact 15951036886); clean-machine dependency verification remains pending.
- [ ] Run ZIP on a clean Windows PC; validate startup, close-to-tray, explicit exit and no SDK dependency.
- [ ] Verify physical mic -> SRV -> native SRV capture endpoint -> Discord/OBS on Windows; test all default input roles, auto/manual setup, recursive-capture guards and supported endpoint formats.
- [ ] Verify two independent PCs on a real LAN: same code, encrypted discovery/audio, no ACKs, zero-peer Connect, dynamic join/leave and abrupt shutdown with no host dependency.
- [ ] Verify Disconnect stops reference sharing while local audio remains available; validate mute disclosure and wrong-room isolation.
- [ ] Test network loss/reconnect, sleep/resume, unplug/replug, default-device changes, sign-in auto-connect and credential persistence.
- [ ] Fix shutdown/default-endpoint restoration, queue lifecycle, crash/failure and audio error handling.
- [ ] Capture real two-microphone test data with consent; compare passthrough vs cancellation and document audible artifacts.
- [ ] Maintain a clear prototype setup guide, known limitations and verified build/run instructions.

### P1 — synchronization, DSP and reliability
- [ ] Separate audio capture/output, networking, crypto, DSP pipeline and GUI into focused modules where appropriate; maintain portable tests.
  - [ ] Normalize compressed prototype source formatting; split workers and tests without changing behavior.
- [ ] Add hardware sample counters and stable capture timestamps; separate monotonic scheduling from UTC epochs.
  - [ ] P0: peer-relative four-timestamp monotonic clock mapping, RTT diagnostics, affine rate model and monotonic capture/deadline integration implemented; CI and real LAN acceptance pending. UTC-based key rotation is hourly with ±24-hour coarse admission, fresh response/liveness and audio sequence-floor checks implemented, CI pending. Persistent replay/resource-exhaustion review remains outstanding.
- [ ] Implement bounded per-peer sequence-aware jitter buffers, loss/reorder handling and stale-reference rejection.
  - [x] Fixed-capacity per-session reference timeline with sequence/timestamp duplicate rejection, reordering, deadline closure and single-use consumption; portable regression passed (2026-12-05). Windows/LAN integration and adaptive jitter remain unverified.
- [ ] Implement GCC-PHAT or equivalent delay estimation, confidence gating and fractional-sample alignment.
  - [x] GCC-PHAT estimator with confidence rejection; deterministic tests passed (2026-12-05).
  - [x] Portable delay tracker and signed cubic fractional interpolation; isolated regression tests passed (PR #2).
  - [x] Streaming adapter deterministic GCC C++20 regression passed for positive/negative delays, neighbor lookahead and gap invalidation; source blobs verified against tested files.
  - [ ] Improve streaming speech quality before enabling alignment by default. The 24 s eSpeak fixture regressed from 11.34 to 3.08 dB peer-only error reduction and from 10.51 to -3.99 dB overlap. Preserve default NLMS frame path; expose experimental A/B toggle. Validate real independent clocks and two-PC audio.
- [ ] Estimate independent microphone sampling-rate offsets; implement asynchronous resampling with drift regression tests (elevated to P0 for functional audio isolation).
  - [ ] Portable delivered-sample/monotonic regression, authenticated optional clock observations, bounded continuous-phase per-peer resampling and A/B control implemented; CI and real microphone validation pending. Do not enable by default until measured cancellation improves. Hardware timestamps, stronger rate confidence and acoustic alignment remain separate work.
- [ ] Add modular ISynchronizer, IVoiceActivityDetector, IReferenceSelector and IPostProcessor contracts as implementations require them.
- [ ] Implement robust double-talk/local-speaker protection, adaptation freeze/recovery and foreground/background or equivalent safe filter recalibration.
- [ ] Avoid filter resets on brief packet gaps; smoothly crossfade reference changes and bypass transitions.
  - [x] Filter-level bounded reference-gap retention, immediate stale-history clearing, expiry and capacity replacement; portable regression and speech benchmark passed (2026-12-05, see docs/TEST_RESULTS.md). Reference timeline added separately; removal crossfades remain pending.
- [ ] Implement acoustic relevance-based dynamic reference selection; benchmark 2, 4, 8+ nodes without a hard room limit.
- [ ] Evaluate PBFDAF for longer acoustic paths; compare NLMS, MWF, MVDR/DANSE candidates on overlapping and contaminated speech.
- [ ] Add optional conservative residual suppression/limiter without damaging speech.
- [ ] Support endpoint sample-rate/channel/format conversion and hardware drift on capture and output.
- [ ] Remove allocations and blocking from real-time DSP paths; instrument deadlines, overruns, queue occupancy and CPU/memory use.
- [ ] Benchmark real end-to-end latency, gaming-load stability, attenuation and desired voice preservation against targets; report limitations.
- [ ] Improve multi-interface discovery, network-change recovery and Wi-Fi multicast behavior; keep membership hostless.
- [ ] Add regression suite for deterministic multi-node simulation, packet loss, independent clocks, moving speakers, silence and simultaneous speech.

### P2 — production security, Windows driver and distribution
- [ ] Review threat model and wire protocol; test nonce uniqueness, epoch transitions, restart replay risks and resource exhaustion.
- [ ] Add protocol fuzzing, interoperability test vectors, strict parsing and bounded authenticated-peer state.
- [ ] Evaluate per-sender session subkeys and durable UUIDs, stronger peer authentication if required, and documented compatibility/version migration.
- [ ] Improve clock/authentication diagnostics without falsely claiming to distinguish wrong secret from clock mismatch; never block zero-peer connection.
- [ ] Audit credential storage, microphone sharing boundaries, permission prompts, local-only behavior and accidental recording/logging.
- [ ] Complete production driver hardening and supported Windows compatibility tests (native driver delivery is now P0).
- [ ] Build and properly sign the driver; test installer/uninstaller, Windows security compatibility, endpoint lifecycle and recovery without bypassing signing.
- [ ] Provide physical-microphone and explicit Internal/VB-CABLE backend dropdowns with automatic verified endpoint selection.
- [ ] Verify clean Windows installation, upgrade, rollback/uninstall and restoration of prior system input; preserve independence from any mandatory VB-CABLE dependency.
- [ ] Add package signing, versioned releases, dependency/license notices, security/privacy documentation, and user-facing troubleshooting.
- [ ] Validate supported Windows versions, common USB/Bluetooth/built-in microphones, Discord/OBS/Teams compatibility and long-duration stability.
- [ ] Establish release gates from repeatable tests; do not label as production-ready before acceptance.

### P3 — optional future capabilities (not needed for initial release)
- [ ] Studio/podcast local multichannel mode, including multiple inputs on one computer without LAN requirement.
- [ ] High-fidelity studio profile, independently isolated tracks, optional consented raw track preservation and non-destructive offline processing.
- [ ] Optional local speaker enrollment with explicit consent; multiple speaker IDs per persistent device UUID, not MAC addresses.
- [ ] Evaluate compact pretrained speaker embeddings and speaker-conditioned separation (recognition alone is not cancellation).
- [ ] Offline suppression of enrolled voices when a peer PC is unavailable; local-only inference, deletion/revocation and no mandatory GPU or cloud.
- [ ] Validate voice-model accuracy, false suppression, mixed speakers, privacy, CPU/latency and safe fallback before enabling.
- [ ] Consider advanced algorithm selection, safe hot swapping and a versioned plugin ABI only if needed.
- [ ] Evaluate Linux/macOS adapters and virtual audio endpoints once Windows is stable.

## 10. Agent workflow and handoff

1. Inspect git status, recent commits, CI, this file and relevant source/docs. Preserve user changes; never reset, force-push, rewrite history, or overwrite unrelated work.
2. Identify the checklist item(s) being addressed and define acceptance criteria. Prefer small coherent changes with tests; avoid adding unrelated features or broad rewrites.
3. Implement the change following the dependency, real-time, privacy and protocol rules. Use the existing stack unless a replacement is justified and approved.
4. Run relevant tests/builds and record exact commands/results. When a blocker cannot be resolved, leave the affected item unchecked with a concise explanation. Do not invent benchmark numbers or claim unrun tests.
5. Update this checklist only for acceptance criteria actually met. Include a dated evidence note (commit/PR, test log, CI run, hardware or reproduction steps) in the relevant docs. Update README/ARCHITECTURE/PROTOCOL when contracts or status change.
6. Commit coherent changes with descriptive messages. Prefer a feature branch/PR for substantial or risky changes; follow explicit owner instructions for direct commits. Do not publish the repository, release externally, change billing, or use secrets without permission.
7. In the handoff, report changes, files, tests passed/failed/not run, remaining blockers, decisions and next priority. Make the repository buildable at each completed milestone where practical.

### Key references
- README.md — current setup and limitations
- docs/ARCHITECTURE.md — actual implementation and design roadmap
- docs/PROTOCOL.md — authoritative wire-format description for SRV1
- docs/TEST_RESULTS.md — historical verified results and limitations
- docs/speech_metrics.json — synthetic test metrics
- .github/workflows/windows.yml — build and packaging workflow

Owner-approved product requirements take precedence over implementation preferences. If a design assumption is uncertain, document it; do not quietly change the product contract.

### Disposable native runtime CI

- [ ] Run the separate trusted-main hosted QEMU guest workflow with Microsoft's Windows Server 2025 Desktop Experience evaluation ISO; no guest network, host mounts, device passthrough, persisted VM image, or host boot changes. Guest alone uses test signing and trusts the exact development public certificate after checksum verification. Keep the ordinary build pipeline independent of VM availability. Guest OS setup, licensing, disk/time limits and runner acceleration must be validated before claiming success.
- [ ] Real installed-driver stereo PCM round-trip probe (48 kHz signed 32-bit, distinct deterministic signals, three matched windows per channel; correlation and amplitude gates). Reuse native endpoint identity checks, do not open physical audio endpoints. Verify install, repair and uninstall in guest. Preserve logs; runtime evidence pending. This is a transport test, not a physical-microphone/Discord/Windows 11 release acceptance or precise latency measurement.

### VB-CABLE-first delivery (owner decision)

- [ ] Verify the single normal Windows installer on a physical Windows PC, including guided cable install, audio setup and exit.
- [ ] Verify interactive ownership-aware cable removal for previously installed, newly installed and uncertain device identities; verify canceled/failed removal and clean application uninstall. Silent uninstall never removes the shared cable.
- [ ] Verify successful CI for the actual per-user desktop installer; do not mark physical driver lifecycle complete based on CI.
- Native driver release and runtime milestones are deferred; preserve prior evidence and source.

### Installer implementation policy (owner decision)

Use native C++/Qt and supported Windows APIs for VB-CABLE dependency management. Do not embed or invoke PowerShell, encoded commands, scripts or shell interpreters from the distributed app. Download only the pinned HTTPS vendor archive after user consent; bound transfer time and size, require SHA-256, extract to a unique temporary directory with path and expansion limits, validate Authenticode chain and expected publisher, preserve the official installer UI and UAC, and fail closed on uncertainty. Normal CI may continue using PowerShell as build tooling; no scripts are embedded to download or elevate dependencies. Publish SHA-256 of the Windows installer. A checksum does not prove publisher identity or malware safety; do not advise disabling security protections. Production signing and physical dependency lifecycle validation remain outstanding.

### Owner UI and synchronization decisions (2026-12-07)

Keep the tray panel's complete decorated frame within the monitor work area (including taskbar clearance and DPI scaling). Use a normal native close control. Missing VB-CABLE: `VB-CABLE is not installed. Click Audio configuration to set up.` Distinguish missing from disabled or ambiguous endpoints. For normal mode default saved-room auto-join, experimental delay alignment and microphone clock correction to enabled when no preference exists; preserve explicit stored opt-outs, retain raw-sharing notice, require a saved valid room and ready audio before automatic joining, and keep diagnostics opt-in. Both experimental toggles are independent; clock-corrected references bypass acoustic alignment and legacy references use acoustic alignment when enabled. Reset alignment coordinates when entering correction. This is per-peer fallback, not simultaneous serial application of both algorithms; retain previous negative benchmark evidence and test combined behavior physically. For vendor signature failures report Windows trust HRESULT or recognized-signature publisher mismatch separately, never bypass verification; inspect pinned vendor package on Windows CI without executing it. Manual official vendor link is a fallback.

### Startup and verified vendor publisher (2026-12-07)

The per-user desktop installer's `Start SameRoomVoice when I sign in` task is checked on clean install; preserve the user's ability to opt out and previous task selections on repair/upgrade. CI must verify the clean-install default without passing `/TASKS=autostart`, then exercise opt-out and uninstall. The official pinned VB-CABLE Pack46 archive was independently retrieved and inspected in Windows CI run 47882738109: Authenticode status Valid, signer simple name `BUREL VINCENT Entrepreneur individuel`, installer SHA-256 `734c35dfa6d98f48782a451633ceb471166ec70d60482fd89a1123d0ee3c4f41`, certificate thumbprint `A77952D93229D0EC36E2543081EEA7D125732B9C`. Physical user testing reproduced the same valid-signature publisher mismatch. Accept this exact publisher name, not a substring or arbitrary signed executable. Keep pinned archive hash, revocation and chain checks, explicit consent, and UAC unchanged. Do not mistake the inspection for a successful driver install.

### Endpoint integration correction

Do not equate a successful installer or desktop compile with working audio. Resolve MMDevice endpoints through their actual adapter topology and SetupAPI interface, endpoint instance property, and software endpoint devnode. Match exact base/variant hardware IDs; only accept the exact vendor adapter + direction-specific standard endpoint label as fallback when base PnP installation is verified. Never use endpoint display name alone or default speakers for routing; exclude cable/SRV capture devices. Automatically select a verified default physical microphone when no saved mic exists, discover active cable endpoints on startup, refresh lists on Windows audio-device change, and show per-endpoint classification diagnostics and actionable statuses. Keep the native driver separate. Test identity policy on CI; actual VB-CABLE capture/render integration and installed-driver behavior require physical acceptance before claiming working integration. Never label a driver disabled solely because detection failed.

### VB-CABLE setup playback preservation and restart

On guided install, default the optional Keep my previous Windows speaker / playback defaults checkbox to checked. Save the console, multimedia and communications render endpoint IDs before vendor setup; restore only roles whose current default is the verified base VB-CABLE render endpoint and whose prior device is active. Preserve unrelated/manual changes. Never select a default speaker by guess, never modify recording roles here. Perform immediate restoration, and on successful setup retain a bounded 24-hour, one-reboot snapshot for the next normal launch; clear it after the post-reboot check or failure. Surface prior device names if recovery fails. A restart is explicitly user-confirmed using the normal Windows restart mechanism, without force flags or automatic reboot. Show a visible read-only, scrollable endpoint report in a dedicated dialog; copy the shown snapshot without closing it. Offer separate playback/recording settings links. Test policy decisions and verify actual playback roles and restart physically before claiming runtime success.

### Mandatory real VB-CABLE integration gate (owner decision)

Normal Windows CI must install the pinned, Authenticode-verified official VB-CABLE package on a disposable GitHub-hosted Windows x64 runner, start Windows Audio services, and assert absent before install, present after install, unique application-resolved render/capture endpoints, actual known-signal PCM round trip, and repeat the transport test from the installed desktop package. Silent app uninstall must preserve the shared cable. A timeout, unsupported hosted environment, unavailable audio services, missing endpoints, or failed sample correlation is a failing gate, not a successful build. Do not publish a new normal artifact before these tests pass. Never change Windows security settings or reboot a hosted runner; if hosted Windows cannot run the signed driver, use a dedicated disposable Windows client VM with reboot support and keep release blocked until evidence exists. CI-only unattended vendor setup flags do not change interactive consent. Physical microphone and GUI validation remain distinct.

### Reboot-capable VB-CABLE integration gate

Actual hosted CI run 47892478086 reproduced the user's failure: Windows exposed CABLE Input, CABLE In 16ch, CABLE Output; rejecting multiple verified render endpoints was incorrect. Prefer the standard endpoint among verified base-driver endpoints and never route to the auxiliary 16-channel endpoint by default. The required `vbcable-vm` job boots a clean QEMU Windows Server Desktop Experience evaluation guest, installs the exact candidate desktop installer and pinned signed VB-CABLE, reboots the guest, proves boot time changed, runs the packaged audio probe, verifies repair/uninstall and requires an explicit serial PASS. No host reboot, test-signing, trust changes or host passthrough. Hosted no-reboot tests are diagnostic only; `windows` and `vbcable-vm` must pass for release. Publish the normal artifact only after both jobs succeed; the internal one-day candidate is not a release. Require both checks on main before auto-merging. The VM is not Windows 11 or a physical mic test; keep that limitation explicit.

### Integration check must fail on skipped VM

Run 47893866681 confirmed the endpoint-selection fix but the hosted probe failed on a PCM32-only assumption and the required VM job was skipped, despite overall success. Share application audio-format negotiation with the VB-CABLE probe (48 kHz, supported Int16/Int32/Float, mono/stereo); keep native PCM32 strict and the existing sample correlation, gain and continuity requirements. Explicitly evaluate the Windows dependency result for the VM job, and use an always-evaluated `integration-required` check for normal runs that fails unless both Windows and VM jobs succeed. Configure this check as required for merging. Hosted no-reboot failure is diagnostic only, never proof of runtime success.

### Confirmed microphone privacy failure (owner decision)

Temporary run 47909952902 proved causal deny/allow/deny on the identical verified cable: native WASAPI capture Initialize returned 0x80070005 under HKCU microphone Deny, transferred 27,840 frames under Allow, strict Qt PCM round trip passed, and denial returned after restoration. In the app, read explicit consent denial only; explain disabled microphone access, open ms-settings:privacy-microphone only after user action, and never edit customer privacy settings or claim missing consent values mean denial. Show a non-repeating warning and accessible settings button. Only isolated CI accounts may temporarily enable capture consent and restore the original values; do not change host GPO, driver signing or machine consent. Hosted actual round trip is now mandatory as well as rebooted VM; both scripts must parse and pass guard fixtures first. Actual GUI and full application audio pipeline remain distinct from the verified cable probe.

### QEMU 8.1/8.2 Windows SMBIOS compatibility

Run 47914485454 hosted real transport passed, while the rebooted guest reported BOCHS_/BXPC____ and UUID mismatch with valid media. Upstream issue https://gitlab.com/qemu-project/qemu/-/issues/2008 documents Windows/SeaBIOS missing SMBIOS 3.x's 64-bit entry point. Force `pc,smbios-entry-point-type=32` for the VB-CABLE guest and verify QMP UUID and entry-point type before resuming its paused CPUs. Retain independent guest UUID and read-only CD checks, real reboot and strict installed PCM tests. No relaxation of release criteria or user privacy.

### PCM timing regression and independent VM validation

Run 48105565576 received the correct VB-CABLE pair and captured audio, but second-window correlation 0.854421 missed 0.90, with 530-frame offset deviation and acceptable gain. The cause was not captured. The probe previously limited writes to 10 ms per poll and requested only 40 ms of render buffering. Use Qt pull-mode playback from a preloaded deterministic memory buffer and push-mode capture to memory, with 250 ms requested buffers for the transport test (not production engine latency), wait for actual playback drain, log timing, state/errors, frame totals and premature idle, and reject errors or incomplete audio. Test every candidate alignment offset, verify with every sample of the 200 ms window, preserve correlation >=0.90, gain 0.70–1.30 and continuity <=960 frames. Include portable regression tests for all eight offset phases, injected/deleted frames, silence and wrong gain. Build and upload the internal candidate before hosted transport; allow rebooted VM to run if the candidate was successfully uploaded even when hosted transport fails. Both Windows and rebooted guest MUST pass, no false green or release on failure. Production DSP and actual physical-microphone/UI validation remain separate.

### Clean guest runtime deployment

Run 48258156667 passed hosted transport (all six correlation scores 1), all C++/guest parser fixtures, and QEMU/guest identity, but stopped at installed --vbcable-missing with no program output. Build warned VCINSTALLDIR missing. Explicitly deploy licensed x64 Microsoft.VC143.CRT files from the VS2022 redistributable directory beside app binaries, verify imports and installed CRT presence, run a packaged runtime smoke test with system-only PATH, and log guest probe exit codes in decimal/hex and SetupAPI diagnostics. Do not assume the loader hypothesis is proven until clean guest succeeds; preserve exact PnP absence/presence rules, signing and real PCM gates.

### Guest process exit-code reliability

Run 48362980550 installed app-local CRTs and ran the actual guest --runtime-check successfully, but the redirected Start-Process object returned null ExitCode. Use a shared .NET Process runner owning the original process handle, bounded wait and concurrent output drain, require a real integer code (never cast null to zero), report hex status, and use it for both guest scripts' probes and installers. Preflight both PowerShell versions with real benign fast exits, errors, negative code, large output, timeouts and launch failure. Do not overwrite the saved startup registry value name in the DLL loop. Preserve first-action guest guards, real absence/presence/PCM/reboot tests and mandatory release gates.

### Pinned Qt Windows capture buffer units

Run 48494580038 proved guest bootstrap, vendor setup, reboot, permissions and installed endpoint discovery, but post-reboot correlation was 0.436069; actual capture was 1,200 frames (25 ms), despite requesting 250 ms. Qt 6.8.3 source backend uses microseconds directly for WASAPI REFERENCE_TIME, unlike its sink's x10 conversion. Apply x10 source request only for Windows Qt 6.8.3, using shared policy for Engine's intended 40 ms and test-only 500 ms capture. Probe targets 500 ms render too, requires >=250 ms allocation, isolates active pump delays from startup, measures capture deliveries, and checks all windows with unchanged integrity thresholds. Test platform/version scoping; do not assume this workaround applies to newer Qt. Actual post-reboot correlation and physical app path remain unproven; never publish on failure.
