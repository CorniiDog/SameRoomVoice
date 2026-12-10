# Optional VB-CABLE acceptance plan

Runtime evidence: not yet executed. Use a Windows machine with the vendor-installed base VB-CABLE and the normal desktop build; no SRV test driver or host security changes needed.

- Without either virtual driver, the configuration dialog remains usable; both backends report unavailable, Apply is disabled, and no speaker is opened.
- With base VB-CABLE only, select the physical microphone and VB-CABLE. Confirm CABLE Output in Discord/OBS receives filtered audio. Verify CABLE Output cannot be selected as the physical source.
- Exit/restart: backend and physical source persist after successful stream startup; Windows recording defaults do not change.
- With both drivers available in an isolated native-driver test VM, switch Internal -> VB-CABLE -> Internal. Native-owned default changes are restored before cable activation; manual device choices remain untouched.
- Disable/unplug a selected endpoint and verify failure is visible, no speaker fallback or recursive capture occurs, and reconfiguration recovers.
- Check mono/stereo PCM32, Float32 and PCM16 cable format negotiation at 48 kHz. Verify identical cleaned samples on both channels, no raw speech bypass, and record actual latency/quality.
- Additional cable variants and multiple matching endpoints must not be automatically selected. Native mode and --diagnostics retain their original behavior; diagnostics has no backend dropdown and never plays audio.

CI compilation and these runtime cases are separate acceptance gates.

## Guided installation (2026-12-06)

The app uses Qt Network, bounded libzip extraction, Windows WinVerifyTrust and ShellExecuteExW directly in C++; no script interpreter or embedded driver. Only explicit consent may launch official setup. HTTPS redirects, unrecognized archive hashes, invalid signatures, unexpected publishers and uncertain device states fail closed. Pack46 URL comes from https://vb-audio.com/Cable/; its SHA-256 is the independently reported fingerprint at https://tools.malwaretips.com/file-scan/bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90 (not a vendor-published checksum). The installer must also pass Windows Authenticode verification and publisher allowlisting. A changed package fails closed; maintainers must verify and update the pin. The official archive could not be fetched in the authoring environment; the current actual signature and installer behavior remain unverified. No silent flags or automatic reboot are assumed. Licensing: https://vb-audio.com/Services/licensing.htm. Professional deployment requires appropriate licensing.

Manual Windows x64 checks (not yet run):

- Missing driver: select VB-CABLE, decline; no download, UAC or settings change. Select again and approve; check the download, signature validation, UAC, vendor setup and cleanup.
- Installed/disabled/ambiguous cable: no install offer; enable or repair through Windows/vendor guidance. Unknown detection fails closed.
- Offline, changed hash, invalid signature, cancelled UAC, installer failure: no activation, previous settings retained, informative error with manual installation option.
- After vendor setup, reboot manually and select VB-CABLE; verify the active unique endpoints before persisting backend. Ensure neither Windows boot/security policy nor the shared third-party driver is modified by SRV uninstall.
- Repeat with the native backend active and in diagnostics; no prompt in diagnostics and no automatic speaker fallback.

CI compiles the native C++ implementation and tests the ordinary installer/uninstaller; it does not download or install VB-CABLE on the runner. Actual publisher and package compatibility remain unverified.

## Regular installer and uninstall ownership

- Clean setup defaults to VB-CABLE; native mode appears only when verified native endpoints exist. Previous unavailable native preference falls back to VB-CABLE.
- Check the single regular main artifact contains Setup-SameRoomVoice.exe, no custom driver payload. Verify install, repair, startup opt-out and silent uninstall (CI).
- Interactive tests pending: pre-existing cable checkbox unchecked; known newly installed device checked; unknown or changed identity unchecked; decline leaves it installed; checked launches verified vendor setup with UAC; canceled/failed removal warns and allows app uninstall. Silent uninstall never invokes cable removal. Verify app and settings removal and absence of remaining microphone sharing.

## UI follow-up

The panel is positioned using the decorated frame after show, with a 10 logical-pixel margin inside the monitor work area. Verify the X/title bar and panel position at 100/125/150% scale, on multiple monitors and with taskbar moved. The verification error now distinguishes WinVerifyTrust HRESULT from a valid signature with unexpected publisher; the official download page is available as a manual fallback. CI inspects the exact pinned vendor ZIP and Authenticode status without executing the installer (non-blocking diagnostic); actual Windows install remains unverified. Test saved-room auto-join with opt-out, missing audio, no room, and reconnect. Test both independent experimental options enabled: acoustic alignment fallback before clock lock, clock-corrected reference after lock, reacquisition and separate toggles. Prior synthetic overlap regression remains relevant.

### Verified Pack46 publisher (2026-12-07)

[Main Windows run 47882738109](https://github.com/CorniiDog/SameRoomVoice/actions/runs/47882738109) independently matched the pinned archive hash and reported `Valid / Signature verified.` for `VBCABLE_Setup_x64.exe`, SHA-256 `734c35dfa6d98f48782a451633ceb471166ec70d60482fd89a1123d0ee3c4f41`, signer `BUREL VINCENT Entrepreneur individuel`, certificate thumbprint `A77952D93229D0EC36E2543081EEA7D125732B9C`. The same publisher name appeared in the user's physical Windows valid-signature rejection. The exact publisher name is now accepted by the native verification logic; the archive pin and Windows trust requirements are unchanged. Vendor installation and removal still require physical Windows validation.

### Endpoint discovery follow-up

Physical user testing reported installed cable unavailable and no selectable microphone. Old implementation required one MMDevice instance property and full PnP ancestry; a missing property or lookup failure blocked both. New discovery tries adapter topology/SetupAPI, instance property, and software endpoint devnode; exact standard adapter + endpoint labels with verified installed base PnP ID are a fallback. The audio configuration shows both detected endpoints, refreshes on Qt device changes, and offers a copyable per-device report. Verify with installed Pack46 on Windows, including default mic, changed device names, cable variants, no cable, disabled endpoints and actual playback-to-capture samples. No automatic system-wide device enabling or undocumented policy changes. CI identity-policy tests do not establish physical integration.

The packaged `srv_native_audio_probe.exe --list` prints a read-only endpoint report. On a Windows PC with VB-CABLE installed, exit SameRoomVoice and close applications using the cable, then explicitly run `srv_native_audio_probe.exe --vbcable` from the installed directory to attempt the existing deterministic stereo PCM32 round-trip test through the verified cable pair only (no physical microphone or speakers opened). This is an opt-in test, not evidence of a passing result; if either endpoint does not support PCM32, the probe reports that limitation. CI runs read-only enumeration and identity tests, not the installed cable probe.

### Playback defaults and restart

- Verify preservation is checked by default; choose distinct playback roles where available. Verify defaults are restored only when vendor setup selected base CABLE Input. Repeat unchecked, on canceled setup, with unplugged prior output, and after choosing Restart later. Verify the bounded one-reboot check on next normal launch within 24 hours; it must not continuously enforce defaults.
- Restart Windows requires explicit confirmation, default No, and uses normal non-forced restart. Physical restart and endpoint preservation remain unverified.
- Open View detected devices and verify visible scrollable text; Copy must preserve the displayed report and leave the dialog open. Refresh updates the report. Check playback and recording settings links.

### Mandatory installed-driver CI

Normal Windows jobs install the pinned official package with verified signature on a disposable hosted runner, start Windows audio services, require application installation-state detection and real PCM transport to pass, and print PnP/audio reports on failure. The actual desktop lifecycle repeats the round trip using installed files and verifies silent app uninstall preserves the cable. No reboot or trust/security changes. Successful integration is required before publication. The first run has not established whether hosted Windows Server audio works; a disposable reboot-capable Windows client VM may be needed. No physical microphone or GUI claim is implied.

### Real failure and rebooting VM gate

Hosted run 47892478086 successfully installed Pack46 but discovered two verified playback endpoints (CABLE Input and CABLE In 16ch) and one capture endpoint (CABLE Output). The old uniqueness rule rejected them. Standard playback is now preferred only among verified base-cable endpoints. A separate mandatory QEMU guest test installs the actual candidate application and verified vendor package, reboots only the guest, checks changed boot time, runs installed PCM transport, repair and uninstall. Guest runtime is not yet proven; Windows Server Desktop Experience is not physical Windows 11. Hosted no-reboot installation remains diagnostic; a guest failure blocks normal publication.

Run 47893866681 verified standard CABLE Input and CABLE Output but failed the old PCM32-only test; its VM was skipped. The probe now uses shared application format negotiation and reports actual selected formats. The new integration-required check fails when the VM is skipped or fails. Runtime success still requires a new passing run.

## Microphone privacy root cause

Run 47909952902 established current-user microphone consent Deny caused WASAPI capture E_ACCESSDENIED. The same endpoint captured 27,840 frames and passed the strict Qt PCM round trip with Allow; restoring Deny reproduced the failure. SameRoomVoice reads explicit denied settings only and provides a user-controlled microphone settings link. CI explicitly enables capture only for verified disposable test accounts and restores original values; hosted and rebooted round trips must pass. The guest uses a per-run SMBIOS UUID marker, with CD identity on bootstrap, and tests parse and exercise its guard before launch. These changes do not establish the actual physical microphone / application pipeline or popup on a user PC.

### QEMU firmware compatibility

Run 47914485454 passed the hosted Windows build and actual PCM round trip but failed before installing VB-CABLE in the rebootable guest: WMI returned BOCHS_/BXPC____, UUID mismatch and valid answer media. Ubuntu's QEMU 8.2.2 defaults to SMBIOS 3.x's 64-bit entry point, which Windows can miss when booted using SeaBIOS (https://gitlab.com/qemu-project/qemu/-/issues/2008). For the VB-CABLE guest force `pc,smbios-entry-point-type=32` and start paused. Use QMP to check the configured UUID and entry-point type before resuming. The guest must independently verify its UUID against the random marker and the original read-only media; neither the safety check nor PCM integrity requirements are relaxed. The firmware workaround still needs the actual rebooted guest run to pass.

### Transport probe timing regression

Run 48105565576 failed correlation (0.854421), not amplitude or microphone permission; the apparent second-window offset differed by 530 frames. The old 40 ms render buffer and polling loop with 10 ms write cap could starve under scheduling delays, but that causal explanation remains unverified. The probe now uses Qt's preloaded pull-mode render, push-mode capture, larger VB-CABLE test-only buffers, full drain, state/timing/frame counters, and full-window sample validation after an all-offset alignment search. Portable regression fixtures reject insertion/deletion, gain and silence failures. Both hosted audio and rebooted guest remain mandatory. A successfully built/uploaded candidate can enter the VM even when hosted audio subsequently fails, allowing firmware and transport failures to be diagnosed independently. These tests are not the application DSP engine or physical microphone acceptance.

### Clean-guest executable startup regression

Run 48258156667 passed all ten C++ tests, hosted audio correlation 1.0 across six windows, and QEMU/guest UUID checks, then failed the installed `--vbcable-missing` probe before vendor installation, with no captured program output or exit code. Its build logs also reported windeployqt could not locate VCINSTALLDIR. Missing redistributable DLLs are a strong hypothesis, not a confirmed loader diagnosis. Discover the VS2022 x64 VC143 redistributable directory via vswhere and deploy official app-local CRT DLLs; verify packaged dependencies and run the packaged runtime check with a system-only PATH. Both clean hosted install and fresh guest require these files and a successful runtime smoke check. Log the exact signed/hex process exit, stdout/stderr sizes, dependency versions and actual SetupAPI failure diagnostics. Keep Missing/Present/Unknown safety semantics and all rebooted transport assertions unchanged. No global runtime install, no weaker probe.

### Guest process exit-code regression

Run 48362980550 confirmed clean guest CRT deployment and actual installed Qt startup, but Windows PowerShell 5.1 Start-Process -PassThru returned a null ExitCode after the probe emitted its PASS line. The new shared guest process runner starts and owns a .NET Process directly, retains its native handle, drains stdout/stderr concurrently, applies bounded waits, requires a real integer exit code and preserves hex status. Both bootstrap and post-reboot probe/installer wrappers use it. Windows PowerShell 5.1 and 7 preflight run actual benign subprocess fixtures including fast zero/nonzero/negative exit, 3010, large dual-stream output, timeout and launch failure. Also keep the startup registry value name separate from the DLL iteration variable. The new runner and real clean guest integration still require CI validation.

### Qt 6.8.3 Windows capture duration correction

Run 48494580038 passed the guest pre-installation probe, installed signed VB-CABLE, and verified a real reboot and post-reboot consent. The first PCM window scored 0.436069, gain 1.00456; the hosted run scored 1.0 for all six windows. The guest requested 250 ms of capture buffering but Qt reported 1,200 frames (25 ms at 48 kHz), while render reported 12,000 frames. Qt 6.8.3's Windows source backend (`src/multimedia/windows/qwindowsaudiosource.cpp`, `QWindowsAudioSource::open`) passes `durationForBytes` in microseconds directly as WASAPI REFERENCE_TIME (100 ns); its sink already multiplies by 10. Correct the requested source bytes by ten only for this pinned Windows Qt version, shared between the actual Engine (intended 40 ms) and the transport probe. The probe targets 500 ms capture/render, requires at least 250 ms actual allocation, measures active pump delay separately from startup, logs capture delivery batches, waits an extended capture tail, and reports all six windows without relaxing any correlation/gain/continuity threshold. Portable regression covers version/OS scope. Qt delivery batches are not native discontinuity flags; the unit mismatch is proven from source and allocation, but whether it caused all post-reboot signal corruption remains to be verified by actual CI. No production DSP changes or 500 ms application buffer.
