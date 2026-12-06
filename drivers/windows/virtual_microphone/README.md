# Native SameRoomVoice virtual microphone

Status: portable PCM transport tested. Experimental WaveRT integration source is now in wavert/. WDK compilation and INF validation passed (run 47570983388); signing and kernel/VM validation are separate.

## Architecture

Implement a dedicated WDK/PortCls WaveRT software audio device using Microsoft's SysVAD or Simple Audio Sample as a reference. Pin and document the upstream revision and retain all applicable license notices before importing sample code. Do not distribute an unchanged sample driver; its capture path generates a tone rather than transporting application PCM.

Preferred first implementation: a paired internal render endpoint and public capture endpoint, sharing a bounded PCM transport. SRV writes processed samples to its own render endpoint; the OS audio engine exposes the capture endpoint as "SameRoomVoice Microphone". The render endpoint is never a system default or a manual selection in SRV. Evaluate capture-only transport later if it offers measurable advantages and a secure producer interface. No automatic VB-CABLE fallback or required dependency; a separately installed base VB-CABLE can be explicitly selected in the app.

## Quality requirements

- Native transport target: mono 48,000 Hz signed PCM32. Internal DSP remains Float32. Quantize only at the endpoint boundary, with saturation. No gratuitous intermediate PCM16 conversion in the local audio path. Network reference format is unchanged until a separately tested protocol revision.
- No AGC, EQ, compression, enhancement, noise suppression, resampling or artificial tone inside the native driver. Windows shared-mode mixing, endpoint formats and external applications can still modify the signal; verify raw/exclusive and shared behavior independently.
- Nominal initial ring capacity: 1,920 samples (40 ms maximum storage, not a 40 ms added latency claim). Measure/tune target occupancy and scheduling; prioritize low delay without starving capture.
- On underrun supply silence, not stale samples. On overrun prefer current audio, record discarded samples and recover timing. Clear the ring on producer replacement, stop and relevant stream/device resets.
- The existing PcmRing is externally serialized, not a lock-free cross-thread queue. WDK integration must use nonpaged storage, bounded transfer sizes and appropriate synchronization at the actual IRQL. Do not copy large untrusted buffers under a spinlock.
- Define supported WaveRT periods, negotiated formats, pin limits and position/notification behavior. Ensure common clock semantics for the paired virtual streams, and handle the physical microphone clock independently in user mode.
- Verify endpoint identity using driver/device instance and endpoint properties, not a broad name substring. Never accidentally select physical speakers as a render sink.

## Driver milestones (required for normal distribution)

- [x] Portable fixed-capacity PCM32 transport, bit-exact ordering, silence on underrun, bounded overrun and reset tests.
- [x] Pinned WDK overlay, distinct native ID/service and INF, MS-PL notices, successful WDK compile. Runtime review remains pending.
- [ ] Implement real render-to-capture transport in WaveRT miniports; replace sample tone path; validate periods, packet positions, stream lifecycle, notification, IRQL and concurrency.
- [ ] Add explicit format support and shared-mode format negotiation; ensure kernel transport has no floating-point operations.
- [ ] Implement versioned signed installer and registered uninstaller, including upgrade/repair, rollback, owned driver/device removal, app cleanup and conditional previous-default restoration. See AGENTS.md installation contract.
- [ ] Implement endpoint discovery and application routing to only our native render endpoint.
- [ ] Modify app GUI to select only physical source; verify native capture endpoint before configuring it for console, multimedia and communications roles.
- [ ] Add signed driver package to Windows build/release pipeline, with driver package tests separate from app tests.
- [ ] Test in an isolated Windows VM, then real hardware: Driver Verifier, repeated start/stop, producer disappearance, device uninstall, suspend/resume, concurrent shared-mode recording clients, overrun/underrun and safe cleanup.
- [ ] Measure bit-exact raw PCM transport, frequency response, distortion, clipping, sample discontinuities, long-run drift, latency and CPU at 48 kHz. Compare source versus native endpoint before DSP and after DSP separately.
- [ ] Obtain appropriate Microsoft release signing through Hardware Developer Center. Do not bypass driver signature enforcement or weaken user system security.

## References

- https://learn.microsoft.com/en-us/samples/microsoft/windows-driver-samples/sysvad-virtual-audio-device-driver-sample/
- https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/developing-a-wavert-miniport-driver
- https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-reqs

## Verification

2026-12-05: compiled and ran PCM ring unit tests locally with GCC C++20 -O2 -Wall -Wextra -Wpedantic. Bit-exact PCM32, underflow silence, overflow accounting, reset and 20,000 randomized read/write operations against a reference queue passed. Header also compiled in freestanding mode with exceptions and RTTI disabled. This establishes portable transport behavior only, not WDK compilation or Windows driver operation.

## Installer contract

The installer expects a dedicated MEDIA-class root hardware ID `ROOT\\SAMEROOMVOICE` and a signed package named `SameRoomVoiceAudio.inf`, `SameRoomVoiceAudio.sys`, and `SameRoomVoiceAudio.cat`. Final INF models and endpoint identity must match this contract. The initial installer lifecycle helper is in `packaging/windows/driver_setup/`; it stages the package, registers the owned root device, and removes the owned device and journaled package without forcing deletion of a driver in use. No actual signed native payload exists yet. See the packaging README for remaining validation.

## Experimental WaveRT overlay (2026-12-05)

Pinned upstream: Microsoft Windows-driver-samples commit bc620750290b6bd463a8168ade5e54255ab9cac7, audio/simpleaudiosample, Microsoft Public License. The build checks out this exact revision separately, keeps the upstream LICENSE and source notices, and applies the SRV overlay using wavert/prepare_sample.py. The overlay adds a bounded spinlock-serialized PCM ring, connects the sample's render and capture byte movers, disables tone generation and disk recording, rejects different-adapter stream pairs, and clears transport on stream transitions. It changes the sample INF hardware ID, service and package filename. It is not a replacement for WDK or driver review.

**Initial format decision:** the experimental KS miniports use 48 kHz stereo PCM32 on both sides, preserving the sample's existing two-channel topology/geometry. The app still processes mono Float32 and duplicates the result to both render channels. There is no intermediate PCM16 output conversion. 1,920 stereo frames (3,840 scalar samples) are retained at most. Native mono topology is a future improvement; no quality or latency target is claimed.

Remaining risks: DMA packet freshness/underrun accounting, sample position and notification behavior, DRM protection transitions, full stream and device teardown, power management, default render endpoint behavior, pin security and driver verifier testing. The overlay does not claim a production-ready or installable driver. The build job only compiles the experimental driver and does not upload or install the unsigned driver. The signed installer path remains gated on a validated native payload.

Development signing workflow and VM test plan: see `packaging/windows/DEV-TESTING.md`.
