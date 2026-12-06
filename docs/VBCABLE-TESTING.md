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
