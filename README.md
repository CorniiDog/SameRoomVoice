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
- Choose between VB-CABLE and the built-in virtual microphone.
- Runs in the Windows system tray.

## Getting started

Each person needs a Windows PC, a microphone, and a connection to the same local network. Use the same version of SameRoomVoice on every computer.

### 1. Download

Open [GitHub Actions](https://github.com/CorniiDog/SameRoomVoice/actions/workflows/windows.yml), select a successful build from the `main` branch that includes VB-CABLE support, and download the `SameRoomVoice-driverless-diagnostics` artifact from the Artifacts section. Despite its name, the archive also contains the normal desktop executable. Extract the ZIP before launching it.

### 2. Set up your microphone

For testing on a regular Windows PC, use **VB-CABLE**:

1. Open `SameRoomVoice.exe`.
2. Open **Audio configuration** and select your physical microphone.
3. Under **Output backend**, choose **VB-CABLE**. If it isn't installed, choose **Yes** to download it and open the official installer.
4. Complete the installation, restart Windows, then select VB-CABLE again.
5. In Discord or your other voice application, set the microphone to **CABLE Output (VB-Audio Virtual Cable)**.
6. Keep your normal speakers or headphones as your playback device. Do not route other applications' playback to CABLE Input.

VB-CABLE is donationware from VB-Audio. [Support the developer](https://vb-audio.com/Cable/). You can also install it manually from that page. SameRoomVoice never installs it without your permission.

SameRoomVoice remembers your selection after audio starts successfully. VB-CABLE does not require the experimental SameRoomVoice driver or changes to Windows recording defaults. Only the standard VB-CABLE device is supported; Cable A/B/C/D are not supported.

### 3. Connect your computers

1. On one computer, generate a room code.
2. Share the code with the other people in your room.
3. Enter the same code on each computer and click **Connect**.
4. Join your voice call as usual.

You do not need to keep the computer that generated the code online. Any participant can disconnect at any time.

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

## Audio output options

| Option | Purpose | Requirements |
| --- | --- | --- |
| VB-CABLE | Test with Discord or another voice application on a normal Windows PC | VB-CABLE (optional guided installation); runtime testing pending |
| Internal | SameRoomVoice's own virtual microphone (default backend) | Experimental native driver; isolated test VM only |
| Diagnostics | Compare original and filtered audio without a virtual microphone | No virtual driver or administrator access required |

To use diagnostics, launch `Start-Diagnostics.cmd` from the extracted desktop archive. You can connect computers and record a local WAV comparison, but diagnostics does not provide a microphone to Discord. See the [diagnostics guide](docs/DIAGNOSTICS.md).

**Native driver developers:** use only an isolated snapshot-backed Windows 11 x64 VM. The native driver has compiled successfully, but installation, streaming, default-device handling and audio quality still need runtime validation. The `SameRoomVoice-DEV-TEST-VM-only` package is test-signed, not production-signed. Follow the [VM testing guide](packaging/windows/DEV-TESTING.md). Do not change security settings on your regular PC.

## Current limitations

- Filtering may not remove every nearby voice and can also affect your own voice.
- The current audio processing adds a 40 ms scheduling delay before other audio latency. The long-term goal is less than 30 ms total added latency.
- The implementation currently supports up to eight simultaneous filter references and buffers up to 64 peer streams.
- Experimental synchronization options are off by default. Physical microphone, LAN, and long-duration testing are still required.
- The native driver is not production-signed, and normal installation and upgrade safety are not yet fully validated.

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
