# SameRoomVoice 0.1.0 — engineering prototype

Hostless C++20/Qt6 cooperative microphone isolation for trusted LAN rooms. The app exchanges encrypted PCM references, applies a conservative NLMS filter with optional experimental GCC-PHAT delay tracking, and routes processed audio to its own native Windows virtual microphone. The native virtual microphone remains the default and required product milestone. Optionally route through an independently installed base VB-CABLE for testing without the SRV kernel driver.

## Optional VB-CABLE backend (Windows)

1. Install the base [VB-CABLE](https://vb-audio.com/Cable/) separately using the vendor's instructions. SRV does not distribute or install it.
2. Extract the desktop build and launch SameRoomVoice.exe normally (not with --diagnostics). Open Audio configuration, select your physical microphone and **VB-CABLE (installed separately)** under Output backend.
3. Select **CABLE Output (VB-Audio Virtual Cable)** as the microphone in Discord or your voice app. Keep your speakers/headphones as the playback device. Do not send other application playback to CABLE Input.
4. To return to the native transport, select **Internal** in Audio configuration after installing the native driver.

The backend choice is saved after successful stream startup. VB-CABLE uses a verified unique base cable pair, negotiates 48 kHz stereo/mono PCM32, Float32 or PCM16 and does not change Windows recording defaults. Missing/ambiguous endpoints fail closed; no speaker fallback. Cable A/B/C/D are not supported. Windows runtime testing is pending; the cable's buffering and shared use can affect latency and audio quality.

## Native Windows testing without a driver

Download `SameRoomVoice-driverless-diagnostics` from the latest successful main Actions run. Extract and launch `Start-Diagnostics.cmd`. No VM, administrator rights, Secure Boot changes or virtual cable are required. Select the physical microphone, connect two PCs and record a local raw/filtered stereo comparison. See [diagnostic instructions](docs/DIAGNOSTICS.md). This is not a virtual microphone yet.

## Development testing (kernel driver only)

**Experimental kernel driver. Use only an isolated snapshot-backed Windows 11 x64 test VM.** The WDK build and INF validation have passed. Actual native installation, endpoint streaming, default switching and audio quality remain unverified. Download the separately marked `SameRoomVoice-DEV-TEST-VM-only` artifact only after a successful full workflow. Each development package uses a fresh ten-year self-signed test certificate; the private key is deleted after packaging. This does not authorize kernel loading under normal Secure Boot, and the GitHub artifact still expires after seven days. Follow [the VM test-signing and installation guide](packaging/windows/DEV-TESTING.md). The ordinary desktop ZIP is not a complete installation.

1. Install the test-signed native package in the disposable VM according to the guide.
2. Launch SRV and select the physical microphone. The app verifies its own paired endpoints and changes the recording defaults after audio opens. Windows Sound settings are the fallback; Discord/OBS can select a specific device.
3. Generate a room code, share only with trusted participants and connect each test machine. Zero peers is normal. Use Disconnect or exit to stop raw microphone sharing. Discord mute does not stop SRV sharing.
4. Test one speaker at a time, then overlap and compare with the diagnostic bypass. Enable Experimental delay alignment only for a separate A/B run; its generated-speech benchmark regressed. Report residual speech, local distortion, latency, dropped frames and recovery. Avoid using real private speech as stored test data.
5. Uninstall in Windows Installed apps, or restore the VM snapshot.

## Build

Install Visual Studio 2022, Qt 6.8 MSVC x64 (Multimedia), CMake, OpenSSL via vcpkg. From a Windows PowerShell terminal:

```powershell
.\tools\build-windows.ps1 -QtDir 'C:\Qt\6.8.3\msvc2022_64'
```

Portable core:

```sh
cmake -S . -B build -DSRV_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build --build-config Release --output-on-failure
```

The GitHub Actions workflow compiles the desktop, tests the portable algorithms, builds the pinned WDK overlay, exercises the installer with an inert fixture, and creates a separate development test-signed package on main pushes or manual dispatches. Pull requests still run desktop/driver compilation and installer lifecycle tests; signing is skipped unless manually dispatched. The first cache-populating build may still be slow. A successful build does not establish kernel runtime quality. See [actual test results](docs/TEST_RESULTS.md).

## Directory map

```
src/app/          Qt tray, audio/network worker and orchestration
src/audio/        PCM boundary conversion
src/dsp/          Replaceable cancellation and synchronization algorithms
src/network/      Bounded reference timeline
src/protocol/     Authenticated wire protocol
src/platform/     Windows endpoint identity, defaults and DPAPI
drivers/windows/  Native WaveRT overlay and PCM transport
packaging/windows/ Installer, helper, signing, VM tests
tests/            Core, DSP, driver, platform and installer regressions
tools/            WAV and speech probes, build utilities
docs/             Architecture, protocol and verification evidence
```

## Limitations

The fixed 40 ms scheduler exceeds the long-term 30 ms target alone. Frame-level wall-clock matching and bounded fractional correction do not solve independent clock drift by themselves. An opt-in delivered-sample clock estimator and continuous-phase per-peer resampler are implemented; simulated regression and physical-room validation remain pending. It preserves legacy SRV1 audio interoperability and is independent of the experimental acoustic-delay toggle. NLMS calibration remains conservative, and reference contamination may suppress the wanted speaker. At most 8 simultaneous filters and 64 buffered peers are selected by the current implementation. Hardware and LAN tests remain essential. Native driver runtime, driver-changing upgrade rollback, multi-user default restoration and production signing remain outstanding. See `AGENTS.md` for acceptance gates.

### Artifact retention

Trusted `main` builds automatically prune older SameRoomVoice artifacts before compilation, retaining the newest successful main installer until its replacement is uploaded. On successful packaging, the consumed intermediate artifacts and previous installer are deleted. Failed runs retain inputs for retries for one day, unless the next main run prunes them. PRs compile and test without uploading packages. Dependency caches, unrelated artifacts and workflow logs are not deleted. GitHub billing updates may lag behind artifact deletion.

Peer timing now uses encrypted monotonic clock probes and a per-peer affine clock model; audio capture grids, local deadlines and peer expiry are independent of OS calendar synchronization. Use matching current builds on all PCs (payload revision 2). UTC authentication uses hourly epochs and tolerates approximately ±24 hours of skew (hour-boundary quantization applies); the timing layer does not modify the OS clock. See [protocol](docs/PROTOCOL.md) and [diagnostics](docs/DIAGNOSTICS.md). Windows CI and physical testing of this revision remain pending.

Native-driver runtime validation is now a separate experimental [disposable VM workflow](.github/workflows/native-vm.yml). It tests installed render-to-capture PCM in a QEMU evaluation guest, independently of the ordinary CI build. See [development testing](packaging/windows/DEV-TESTING.md) for limitations. No runtime pass is claimed until the guest reports one.
