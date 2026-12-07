# Windows installation

The normal per-user installer is `Desktop.iss`. It installs the desktop app without a native driver, registers an uninstaller in Installed apps and offers optional sign-in startup. Uninstall requires the tray app to exit, restores any journaled native recording defaults, clears this account's SameRoomVoice settings, and removes the app and its startup entry. The optional VB-CABLE removal checkbox is checked only for a verified device identity recorded after guided installation; otherwise unchecked. Silent uninstall never removes VB-CABLE. The official vendor setup performs driver removal, with UAC and any reboot left to the user. Actual interactive driver removal is not yet verified. `test-desktop-installer.ps1` builds and tests the actual normal installer in Windows CI without touching VB-CABLE.

## Deferred native driver packaging

# Windows installer and uninstaller

Installer/helper source compiled on Windows (run 47568394602). Real native lifecycle remains unverified. Experimental WDK overlay and native-only app routing source exist; signed driver package, release validation and final signing process are not available yet. Do not distribute this as a working installer.

## Layout

- `SameRoomVoice.iss`: Inno Setup 6.3+ x64 installer, Apps / Installed apps registration, startup task, and generated uninstaller.
- `driver_setup/main.cpp`: dedicated elevated servicing helper, built by CMake on Windows as srv_driver_setup.exe. Uses SetupAPI/NewDev for a root-enumerated MEDIA-class device.
- `build-installer.ps1`: validates release inputs, stages a fresh payload, invokes ISCC.

## Startup

The installer checkbox **Start SameRoomVoice automatically when signing in to Windows (all users)** is selected by default. The installer writes its own machine-wide Run entry pointing to the installed application with --startup. Uninstall removes this entry. Users can opt out during installation or disable it in Windows Startup Apps. Launches occur at user sign-in, not pre-login boot. The tray panel stays hidden for --startup. Joining a room is separately opt-in via the application's saved-room setting; the setting does not write a second startup registry entry. Existing prototype HKCU startup entries are not migrated yet. Single-instance handling and multi-user audio sharing behavior still require testing.

## Build and release gates

Install Inno Setup 6.3 or later. Compile the Windows app and helper using the standard CMake/MSVC process. A future native build must generate a native-endpoint-ready.json beside the signed executable only after native-only endpoint routing is implemented and tested:

```json
{"nativeEndpointOnly":true,"hardwareId":"ROOT\\SAMEROOMVOICE","appSha256":"<SHA256 of signed SameRoomVoice.exe>"}
```

The release driver folder must contain the Microsoft-signed native audio catalog, INF and SYS using the filenames in the driver README. The application and helper must be Authenticode-signed. Include applicable dependency licenses in the app payload. Current historical ZIPs cannot pass these gates. Do not create a fake manifest to bypass them.

```powershell
.\packaging\windows\build-installer.ps1 -NativeAppDir dist-native -SignedDriverDir signed-driver -DriverHelper build\Release\srv_driver_setup.exe -Iscc 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe' -Version 0.1.0
```

Sign the generated setup executable and uninstaller as part of the eventual release signing pipeline (not implemented yet). The catalog signature check alone does not prove the Windows kernel will accept the package or that the INF belongs to the intended product. Verify Microsoft driver signing and catalog membership with the release tooling and clean VM.

## Safety and limitations

The helper refuses to act while SameRoomVoice.exe is running in any session. It checks the MEDIA setup class and exact SRV root hardware ID; it refuses pre-existing devices/packages on install, journals the published OEM INF name and verifies that INF against the bundled copy before removal. It does not use forced driver removal. Windows can require a restart. The installer supports same-driver app upgrades and repair when all three driver files match. Driver-changing upgrades require uninstall/reinstall until transactional replacement is verified. Close the tray app before servicing. Native endpoint availability, default-role restoration, user-profile settings removal, firewall cleanup, cross-user lifecycle, rollback under interruption and signed installer/uninstaller are outstanding. The app does not currently create firewall rules. Do not assume that a successful helper exit proves that the recording endpoint is functional. If removal fails, retain the installed package/journal and retry after addressing the error. Installer rollback recovery after a crash or failed journal copy is not yet guaranteed; do not run on a production PC until verified.

## VM acceptance checklist

- [ ] Compile helper with MSVC, compile Inno installer with a genuine signed native payload, verify setup/uninstaller signatures.
- [ ] Clean Windows 11 x64 install; correct capture/render endpoints; no VB-CABLE; run as non-admin.
- [ ] Default-enabled sign-in launch, no startup window, opt-out, no unsolicited room connection, Windows Startup Apps disable.
- [ ] Exit app and uninstall; native endpoints and owned package removed, startup entry removed, previous defaults restored without overriding user changes.
- [ ] Retry and recovery after denied elevation, interrupted installation, active app, locked driver, missing package/journal, and reboot.
- [ ] Upgrade, repair, rollback, and optional per-user configuration/credential deletion.
- [ ] No unrelated audio device or driver changes; test multiple users and repeated installs.

References: Microsoft SetupAPI/NewDev documentation; Inno Setup event functions and registry/task documentation.

Development-only package and isolated VM procedure: see `DEV-TESTING.md`. The build generates a ten-year, nonexportable self-signed development certificate and signed payload, then destroys its private key; no BCD or security settings are changed by SRV. Release signing remains separate.
