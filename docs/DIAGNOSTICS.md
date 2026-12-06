# Native Windows diagnostic testing (no driver required)

**Do not change Secure Boot, TPM, BitLocker or driver signing settings.** This package is an ordinary user-mode application, not the final virtual microphone product. It needs no administrator rights and installs no driver.

Download the successful main build's **SameRoomVoice-driverless-diagnostics** artifact, extract the entire ZIP to a local directory, and double-click Start-Diagnostics.cmd (or run SameRoomVoice.exe --diagnostics). Keep Qt DLLs and plugin directories next to the EXE. Windows may display publisher reputation warnings for the unsigned application; verify the repository and exact build first, and respect local security policy.

1. Close any existing SameRoomVoice process. Open Audio configuration and choose a physical microphone. Current capture supports 48 kHz mono/stereo float, PCM16 or PCM32.
2. On two PCs in the same trusted LAN, generate a room code on one and manually enter it on the other. Click Connect on both. Allow only intended private LAN traffic if Windows prompts. Confirm the peer count on each PC. Raw audio is shared while connected, even if other voice apps are muted.
3. With everyone consenting, click Record comparison WAV on one PC and choose a local file. Speak in turn, then simultaneously. Stop recording before 60 seconds or let it stop automatically.
4. Open the stereo WAV in an audio editor. Left is the exact raw capture block; right is the filtered result from the same block. Solo each channel and compare target voice preservation, unwanted speech, artifacts and silence. Use the bypass checkbox for a control recording, and the experimental alignment checkbox only for a separate A/B run. Do not change toggles mid-measurement.
5. Note peer count, dropped blocks, microphone models, separation, test condition and any failures. Recordings stay local; do not upload private speech without explicit consent. Disconnect or Exit when finished.

The recording is opt-in, excludes already-queued pre-recording blocks, is bounded to 60 seconds, and is finalized atomically. No audio is played through speakers; no recording defaults are modified. A detected timestamp discontinuity discards the comparison rather than silently hiding missing data. File writing happens on the audio worker, not the DSP thread; storage contention remains a diagnostic limitation. Actual hardware capture, LAN behavior, voice isolation and endpoint latency remain to be validated.

The driverless mode does not expose audio to Discord. The final product still requires a validated, Microsoft-signed native virtual microphone. Do not buy signing credentials until the live cancellation test is satisfactory and the driver has been independently reviewed.
