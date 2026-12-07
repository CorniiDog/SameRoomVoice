# Temporary audio capture findings

Evidence from run 47906069849, preflight job 146930823901 and Windows job 146931017295:

- Both guest scripts parse under Windows PowerShell 5.1 and PowerShell 7; all nine isolated identity cases pass under both engines.
- Native WASAPI activates the verified cable capture endpoint and retrieves its mix format, but IAudioClient::Initialize(shared, 100 ms) returns E_ACCESSDENIED (0x80070005). Qt reports the same underlying COM error, with zero captured bytes.
- Native render starts and transfers 28,320 frames (59 packets) in the first experiment; Qt render also writes bytes. This is not a successful PCM round trip.
- MFStartup and the Media Foundation resampler COM activation return S_OK. Console, explicit COM MTA and GUI contexts reproduce the capture denial.
- Microphone privacy settings or policy are the leading hypothesis, not yet proven. The new lightweight audit queries specific consent and policy values and reproduces the same test with the exact existing diagnostic installer. It does not change privacy settings, GPO, driver trust or boot policy.
- Existing rebooted guest test remains independent. No release or merge authorized by this evidence.

## Permission audit run 47909046898

The HKLM microphone ConsentStore Value was Allow. The queried HKLM desktop consent and AppPrivacy values were absent. Windows PowerShell 5.1 threw a terminating PSArgumentException when reading the existing HKCU microphone key's missing Value property, despite -ErrorAction SilentlyContinue. Thus no HKCU desktop permission, service state, or WinRT access status was obtained. Replace that lookup with read-only Microsoft.Win32.Registry.GetValue and distinguish missing from unreadable; validate the script with the actual parser before running it. No privacy-policy changes are made.

## Corrected audit run 47909320993 / job 146942173151

Windows PowerShell reported effective WinRT AudioCapture access DeniedByUser. PowerShell 7 and the post-test Windows PowerShell audit observed HKCU ConsentStore microphone Value=Deny, NonPackaged Value=Allow. HKLM Value=Allow and queried machine/user/MDM policy values absent. Audio services running during the reproduced native WASAPI Initialize failure 0x80070005. The baseline denial is strongly attributable to current-user microphone consent. To establish causality, a temporary A/B/A test must reproduce denial, change only the ephemeral runner account's microphone consent to Allow, require native captured frames and strict Qt PCM round trip on the same verified cable, restore the original value in finally and reproduce denial. No physical mic capture, customer machine changes, or production changes. This test has not yet run.
