# Development-only Windows VM package

Use a disposable Windows 11 24H2 x64 VM, with a snapshot. Never install the
experimental driver on a daily-use machine. The development package is separate
from the production signing path. CI creates a temporary, nonexportable
self-signed certificate, signs the SYS before regenerating the CAT, signs the
catalog, app, helper, installer and uninstaller, then deletes its private key.
The public CER is shipped with the development package and has a ten-year
validity period from issuance. This only extends test-certificate validity;
it does not grant Microsoft trust, enable normal Secure Boot installation,
or extend GitHub artifact retention. Each CI build still generates its own
certificate and destroys the private key, so a new package has a new signer.

## VM setup and testing

1. Follow Microsoft's documented test-signing procedure on the disposable VM
   only: https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option
   Setup queries the test-signing Code Integrity flag and refuses to run without
   it. Setup never changes BCD, Secure Boot, HVCI or other security settings.
2. Verify the artifact and SHA256 hashes from this public repository's trusted main workflow. Import
   only the expected public certificate into the VM's LocalMachine Trusted Root
   and Trusted Publishers stores as described by Microsoft:
   https://learn.microsoft.com/en-us/windows-hardware/drivers/install/installing-test-certificates
3. Run the development setup, or execute test-native-vm.ps1 -ConfirmDisposableVM
   in elevated PowerShell inside the VM. The harness checks the exact native
   root hardware ID/service, status, startup, uninstall registration,
   same-package repair, uninstaller signature and removal. It leaves logs.
4. With a microphone connected, select it in SRV and confirm all three recording
   defaults switch after audio opens. Change one role manually, exit SRV, and
   verify only the still-owned roles restore. Check recovery after audio failure
   and reinstallation. Real capture/render fidelity, Driver Verifier,
   suspend/resume and multi-user behavior must also be tested.
5. Restore the snapshot when done. Do not trust the test certificate on your
   everyday PC. New CI runs generate new certificates and driver packages;
   upgrades involving changed driver bytes currently require uninstall/reinstall.

## Production signing

Test signing does not require an EV certificate or Partner Center account.
For a normal Windows installation with release signing, register for the
Microsoft Windows Hardware Developer Program using the required EV
certificate; submit the driver for Microsoft's attestation signing or
HLK/WHCP certification as applicable. Keep signing keys outside the source
repository and do not use the development certificate for distribution.

https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/code-signing-attestation
https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/driver-signing-offerings

## Hosted disposable guest test

The independent [Disposable native audio VM workflow](../../.github/workflows/native-vm.yml) is manual-only. Dispatch the Windows build workflow on main with native_lab enabled, then dispatch the VM workflow using the successful lab build ID. Its artifact is SameRoomVoice-Native-Driver-Lab. It downloads the official Microsoft Server 2025 evaluation ISO (Desktop Experience, index 2 verified), creates a blank isolated QEMU disk, performs unattended installation, enables test signing and reboots only the guest, verifies the build's checksums and imports its public certificate only in the guest. No guest network or host paths are exposed. The guest runs this harness with `-VerifyAudio` to exercise the real native endpoints and then uninstalls. The host requires an explicit serial PASS and destroys the guest disk. Logs expire after three days. The workflow can be run manually with a successful current main build ID. The evaluation image is used for short-lived evaluation, not redistributed or cached. Hosted acceleration, disk space, guest installation and audio transport are experimental until an actual run completes. Windows Server is not a substitute for physical Windows 11 acceptance. No production signing or daily-use system policy changes.
