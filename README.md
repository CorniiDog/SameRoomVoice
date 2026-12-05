# SameRoomVoice 0.1.0 — engineering prototype

SameRoomVoice is a Windows-first, hostless C++20/Qt6 cooperative microphone isolation utility. PCs in a trusted LAN room exchange raw PCM microphone references through encrypted UDP multicast; each PC independently filters its physical microphone and outputs to a virtual cable. The source includes a buildable portable core and a **not yet compiled or validated Windows/Qt application**. It is not a finished or signed Windows product.

## Status and limitations

- Verified in Linux: portable C++ core compiled with GCC 14.2 / OpenSSL 3.5.7; automated tests passed. The offline WAV test uses eSpeak-generated two-person speech with simulated acoustic paths (see `docs/TEST_RESULTS.md`).
- Windows GUI, audio I/O, multicast on real PCs, default-device switching, Windows packaging and end-to-end latency have not been compiled/run here. The Windows build workflow is provided but has not been executed. No Windows EXE or driver binary is included.
- A separately installed **virtual audio cable** is required for the prototype. A custom SameRoomVoice signed WDK driver is not included. A conventional VB-CABLE installation is one possible option; obtain it directly from https://vb-audio.com/Cable/ and follow its license/installation instructions. This repository does not redistribute it. Never choose physical speakers as the output.
- The initial filter is conservative NLMS with bounded peer-dominant calibration, not a complete solution for arbitrary moving speakers and simultaneous speech. Live synchronization is only approximate wall-clock block matching with fixed 40 ms lookahead. GCC-PHAT, asynchronous resampling, robust clock offset estimation, packet-loss concealment, PBFDAF, multichannel Wiener filtering and neural speaker profiles are **not implemented**. Latency is not verified, and the original 30 ms target is not met by the current lookahead alone.
- The desktop currently supports 48 kHz signed 16-bit PCM mono or stereo endpoints; other formats are not automatically resampled. It uses a maximum of 8 simultaneous reference filters (configurable in source), 64 buffered streams and 1024 recent session records as bounded resource guards, not a room participant limit. Selection is first available in session ordering, not optimal relevance selection.
- Prototype audio/Qt and DSP scheduling are not hard real-time: bounded SPSC queues isolate the workers but Qt and timeline containers allocate; no MMCSS or CPU/deadline guarantees. Real rooms, network devices, clock drift and microphone AGC can substantially degrade filtering.
- Qt default endpoint changes use an unofficial Windows PolicyConfig COM interface; the program verifies all three roles, with a manual OS Sound settings fallback. This is not a supported Windows API and has not been exercised here. Application-specific Discord settings may override the default. On exit the external cable remains installed and may remain the default microphone; restore your original Windows input manually when finished. Disconnect stops sharing, while leaving the local audio path active.
- Auto-connect is at **Windows user sign-in**, not pre-login system boot. Room credentials are saved with Windows DPAPI; on other OSes no room code is persisted. Network state warnings are nonblocking. Network interface selection and network-change recovery are rudimentary; default interface only. No firewall rules are automatically created.
- **Privacy:** raw microphone audio is transmitted to all authenticated room participants while connected, regardless of Discord mute state. Connect only to trusted participants. Use Disconnect or exit to stop sharing. The room code is the shared credential; it must be randomly generated. There is no individual authorization or voice recording/storage in the desktop. This is not a production-audited security protocol.

## Build on Windows x64

Install Visual Studio 2022 with Desktop development with C++, CMake, Git, Qt 6.8 MSVC 2022 64-bit with Qt Multimedia, and vcpkg. Bootstrap vcpkg according to https://learn.microsoft.com/vcpkg/get_started/get-started-msbuild. Use an ordinary user session to run the app. In PowerShell from the repository:

```powershell
# Substitute actual installation locations.
$env:VCPKG_ROOT = 'C:\dev\vcpkg'
.\tools\build-windows.ps1 -QtDir 'C:\Qt\6.8.3\msvc2022_64'
```

The script builds Release, runs CTest, copies runtime DLLs and calls `windeployqt`, then creates `SameRoomVoice-windows-x64.zip`. This script has not been run in a Windows environment. You can also upload the source to a private GitHub repository and run the included **Windows x64 build** Actions workflow. Download the artifact if the workflow succeeds. The CI workflow uses third-party Qt installation tooling and GitHub-hosted Windows runners; review it before use. It does not build or sign a driver. Qt and OpenSSL redistribution obligations apply if you distribute binaries.

## Native endpoint development branch

The current native-driver branch no longer selects VB-CABLE or any other third-party render endpoint. It requires the owned native device and fails closed if the endpoints cannot be verified. A working signed driver and installer are not yet available. The following cable-dependent instructions describe only historical builds.

## Run the historical prototype (after building)

1. Install a trusted matching virtual cable on each test PC, and configure its playback/recording formats to 48 kHz. Set the physical microphone to 48 kHz if necessary. Start `SameRoomVoice.exe` on each PC. Allow private-LAN UDP traffic on port 45862 if Windows Firewall prompts. Do not expose the port to the internet.
2. In Audio configuration choose Auto configure (only when one matching cable is detected), or Configure manually. Select the physical microphone and the matching virtual cable playback and recording endpoints. The latter becomes the default input for all three Windows roles when supported; otherwise set it manually in Sound settings. Verify Discord input is the cable recording endpoint (e.g. CABLE Output), not its playback endpoint.
3. Generate a room code on one PC, share it securely with the other participants, enter it on all PCs, and click Connect. A zero-peer warning is normal; peers can arrive at any time. Generate a new code when membership changes.
4. Speak into each microphone separately during initial calibration; then test simultaneous speech. Noisy/moving rooms may require disconnect/reconnect to recalibrate. Toggle Disable cooperative filtering to compare results. Restore your original recording endpoint before exiting, if needed.
5. If peers fail discovery, verify same LAN/subnet, that router/AP allows multicast, firewall, code and system clock. Do not disable security controls globally. This prototype uses a time-based alignment approximation and may fail even when peers authenticate correctly.

## Portable core (Linux/macOS/Windows with OpenSSL and CMake)

```sh
cmake -S . -B build -DSRV_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build --build-config Release --output-on-failure
# WAV input/output: mono PCM16 at 48 kHz with already-aligned frame boundaries
./build/srv_wav local.wav peer_reference.wav cleaned.wav nlms
# Reproduce synthetic speech test (eSpeak + numpy + scipy required)
python tools/speech_test.py ./build/srv_wav out/speech
```

On Windows use `build/Release/srv_wav.exe` instead of the Unix executable path. The TTS test uses eSpeak, not ChatGPT voice. All source and test data can be regenerated locally.

## Directory map

```
src/app/          Qt tray, setup, audio/network worker and DSP orchestration
src/dsp/          Replaceable filter interface, NLMS/pass-through, SPSC queue
src/protocol/     Room code, packet encryption, key derivation, replay window
src/platform/     Windows default endpoint, DPAPI, startup integration
resources/        QSS styles
tools/            WAV CLI, synthetic speech test, Windows packaging script
tests/            Portable core tests
docs/             Technical design, protocol and actual test results
.github/workflows/ Windows build workflow (unrun)
```

No separate processes are required by SameRoomVoice itself; the virtual cable is an independently installed OS audio driver. See `docs/ARCHITECTURE.md` and `docs/PROTOCOL.md` for the implementation contracts and roadmap.
