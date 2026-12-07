# Temporary audio capture findings

Evidence from run 47906069849, preflight job 146930823901 and Windows job 146931017295:

- Both guest scripts parse under Windows PowerShell 5.1 and PowerShell 7; all nine isolated identity cases pass under both engines.
- Native WASAPI activates the verified cable capture endpoint and retrieves its mix format, but IAudioClient::Initialize(shared, 100 ms) returns E_ACCESSDENIED (0x80070005). Qt reports the same underlying COM error, with zero captured bytes.
- Native render starts and transfers 28,320 frames (59 packets) in the first experiment; Qt render also writes bytes. This is not a successful PCM round trip.
- MFStartup and the Media Foundation resampler COM activation return S_OK. Console, explicit COM MTA and GUI contexts reproduce the capture denial.
- Microphone privacy settings or policy are the leading hypothesis, not yet proven. The new lightweight audit queries specific consent and policy values and reproduces the same test with the exact existing diagnostic installer. It does not change privacy settings, GPO, driver trust or boot policy.
- Existing rebooted guest test remains independent. No release or merge authorized by this evidence.
