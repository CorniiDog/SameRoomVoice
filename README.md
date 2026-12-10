# SameRoomVoice

**Play together in the same room without everyone hearing your voice twice.**

SameRoomVoice is a Windows application designed for people who game or join voice calls on separate computers in the same room. When one person speaks, nearby microphones often pick up the same voice, creating an echo for everyone else in the call.

SameRoomVoice helps reduce that problem by allowing computers on the same local network to share microphone audio and work together to filter out nearby voices.

> **Development status:** v0.1.0 is an early engineering prototype. Real-room filtering quality and VB-CABLE integration still need testing. The built-in virtual microphone driver is experimental and is not ready for installation on everyday computers.

## Features

- Designed to reduce other room participants' voices in your microphone while preserving your own.
- Works over your local network with encrypted microphone sharing.
- No account, cloud server, or designated host required.
- Join or leave a room using a shared room code.
- Uses VB-CABLE as the default virtual microphone.
- Runs in the Windows system tray.

## Getting started

Each person needs a Windows PC, a microphone, and a connection to the same local network. Use the same version of SameRoomVoice on every computer.

### 1. Download

Open [GitHub Actions](https://github.com/CorniiDog/SameRoomVoice/actions/workflows/windows.yml), select the latest successful regular `main` build and download **SameRoomVoice-Windows-x64**. Extract the ZIP and run `Setup-SameRoomVoice.exe`. This is the only download needed for normal use. No VM or experimental kernel driver is required. The archive includes `SHA256SUMS.txt` to verify the installer file. The prototype installer is not production-signed; do not bypass security warnings.

### 2. Set up your microphone

For testing on a regular Windows PC, use **VB-CABLE**:

1. Launch SameRoomVoice from the Start menu.
2. Open **Audio configuration** and select your physical microphone.
3. VB-CABLE is selected by default. If it isn't installed, choose **Yes** to download it and open the official installer.
4. Complete the installation, restart Windows, then select VB-CABLE again.
5. In Discord or your other voice application, set the microphone to **CABLE Output (VB-Audio Virtual Cable)**.
6. Keep your normal speakers or headphones as your playback device. Do not route other applications' playback to CABLE Input.

[Support the developer](https://vb-audio.com/Cable/). You can also install it manually from that page. SameRoomVoice never installs it without your permission.

SameRoomVoice remembers your selection after audio starts successfully. VB-CABLE does not require the experimental SameRoomVoice driver or changes to Windows recording defaults. Only the standard VB-CABLE device is supported; Cable A/B/C/D are not supported.

### 3. Connect your computers

1. On one computer, generate a room code.
2. Share the code with the other people in your room.
3. Enter the same code on each computer and click **Connect**.
4. Join your voice call as usual.

You do not need to keep the computer that generated the code online. Any participant can disconnect at any time. Automatically joining a saved room is enabled by default for new settings; uncheck it to prevent automatic microphone sharing on launch. A saved room and working audio configuration are required.

## How it works

Each computer captures its own microphone and shares audio with the other computers in the room. SameRoomVoice compares these signals to estimate which sounds came from other participants and reduce them before sending the cleaned audio to your voice application.

```mermaid
flowchart LR
    A[Your microphone] --> B[SameRoomVoice]
    C[Nearby computers] <-->|Encrypted local network| B
    B --> D[Virtual microphone]
    D --> E[Discord or voice app]
```

**Privacy:** room participants receive your raw microphone audio while connected, even if you mute yourself in Discord. Only share room codes with people you trust. Click **Disconnect** or exit SameRoomVoice to stop sharing.

## Uninstall

Exit SameRoomVoice from the system tray, then open Windows **Settings → Apps → Installed apps → SameRoomVoice → Uninstall**.

If VB-CABLE is present, the uninstaller asks whether to remove it too. The box is checked only when SameRoomVoice verified that it installed the device. Existing or uncertain installations are unchecked. You can change the selection. VB-Audio's official setup handles removal; choose Remove Driver and restart if requested. Silent uninstall always leaves VB-CABLE alone. Saved SameRoomVoice settings and its startup entry are removed.

## Diagnostics

For a local raw/filtered recording comparison, run `Start-Diagnostics.cmd` in the installed application directory. See the [diagnostics guide](docs/DIAGNOSTICS.md).

## Current limitations

- Filtering may not remove every nearby voice and can also affect your own voice.
- The current audio processing adds a 40 ms scheduling delay before other audio latency. The long-term goal is less than 30 ms total added latency.
- The implementation currently supports up to eight simultaneous filter references and buffers up to 64 peer streams.
- Experimental delay alignment and clock correction are enabled by default in normal mode; clock correction takes priority for each peer once ready, with delay alignment as a fallback. Both can be disabled independently. Prior delay-alignment testing showed degraded overlap performance; real-room combined behavior is unverified.
- The experimental native driver is deferred and excluded from the normal installer.

## For developers

SameRoomVoice uses C++20, Qt 6, OpenSSL and Windows audio APIs. The filtering and networking core can be tested without a Windows audio device.

**Windows build:** install Visual Studio 2022, Qt 6.8 MSVC x64 with Multimedia, CMake and OpenSSL through vcpkg. Run from PowerShell:

```powershell
.\tools\build-windows.ps1 -QtDir 'C:\Qt\6.8.3\msvc2022_64'
```

**Portable core and tests:**

```sh
cmake -S . -B build -DSRV_DESKTOP=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build --build-config Release --output-on-failure
```

### Native driver development (deferred)

The native driver source is retained. Developers can manually dispatch the Windows workflow with `native_lab` enabled to build the separate lab package. VM tests are also manual. Never install the experimental native driver on a daily-use PC. See [VM testing](packaging/windows/DEV-TESTING.md).

### Technical documentation

| Document | Contents |
| --- | --- |
| [Architecture](docs/ARCHITECTURE.md) | Audio processing, synchronization, networking and design |
| [Network protocol](docs/PROTOCOL.md) | Encryption, room discovery and peer timing |
| [Test results](docs/TEST_RESULTS.md) | Recorded build and test evidence |
| [VB-CABLE testing](docs/VBCABLE-TESTING.md) | Backend acceptance tests |
| [Native driver](drivers/windows/virtual_microphone/README.md) | Driver design and signing requirements |
| [Windows packaging](packaging/windows/README.md) | Installer and removal behavior |
| [Development roadmap](AGENTS.md) | Engineering requirements, milestones and outstanding work |
| [GitHub Actions](.github/workflows/windows.yml) | Build, test and packaging automation |
| [Native VM workflow](.github/workflows/native-vm.yml) | Isolated native driver runtime tests |

GitHub Actions builds and tests the project. A successful compile does not establish real-world audio or driver safety. Downloadable artifacts are temporary; successful main builds prune superseded packages (see the [cleanup policy implementation](tools/cleanup-action-artifacts.py)).

The installer checks **Start SameRoomVoice when I sign in** by default on a clean installation. You can uncheck it or disable it later in Windows Startup Apps.

During guided VB-CABLE setup, **Keep my previous Windows speaker / playback defaults** is checked by default. SameRoomVoice saves existing playback defaults and attempts to restore them if setup changes them to VB-CABLE. Choose Restart Windows (after saving work) or Restart later. A one-time post-reboot check runs on the next normal launch within 24 hours. No forced restart or default speaker guess is used.
