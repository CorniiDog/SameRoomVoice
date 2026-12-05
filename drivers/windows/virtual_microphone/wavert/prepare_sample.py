"""Create the experimental SRV WaveRT source tree from a pinned MS-PL sample.

Run only in the separately checked-out upstream repository. Fail if an
expected source pattern changes. Never build a clean sample as SRV.
"""
from pathlib import Path
import argparse
import re
import shutil
import subprocess

UPSTREAM_REVISION = "bc620750290b6bd463a8168ade5e54255ab9cac7"
HERE = Path(__file__).resolve().parent


def replace_once(text, old, new):
    count = text.count(old)
    if count != 1:
        raise RuntimeError(f"Expected exactly one occurrence ({count} found): {old[:100]!r}")
    return text.replace(old, new, 1)


def encoding_for(path):
    # Git working-tree-encoding converts INX files to UTF-16 on Windows.
    prefix = path.read_bytes()[:3]
    if prefix.startswith((b"\xff\xfe", b"\xfe\xff")):
        return "utf-16"
    if prefix.startswith(b"\xef\xbb\xbf"):
        return "utf-8-sig"
    return "utf-8"


def read(path):
    return path.read_text(encoding=encoding_for(path))


def write(path, text):
    # Preserve the upstream INF/BOM encoding and normalize line endings.
    path.write_text(text, encoding=encoding_for(path), newline="\n")


def prepare(root):
    revision = subprocess.check_output(
        ["git", "-C", str(root), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != UPSTREAM_REVISION:
        raise RuntimeError(f"Unexpected upstream revision: {revision}")

    sample = root / "audio" / "simpleaudiosample"
    main = sample / "Source" / "Main"
    filters = sample / "Source" / "Filters"
    shutil.copyfile(HERE / "Bridge.inl", main / "SrvBridge.inl")
    shutil.copyfile(HERE.parent / "transport" / "PcmRing.hpp", main / "SrvPcmRing.hpp")

    adapter = main / "adapter.cpp"
    source = read(adapter)
    marker = 'extern "C" DRIVER_INITIALIZE DriverEntry;'
    source = replace_once(source, marker, "void SrvInitializeBridge();\n" + marker)
    source = replace_once(source, '    DPF(D_TERSE, ("[DriverEntry]"));',
                          '    DPF(D_TERSE, ("[DriverEntry]"));\n    SrvInitializeBridge();')
    # The sample's disk recording code must never be enabled by registry settings.
    marker = "    ntStatus = GetRegistrySettings(RegistryPathName);"
    source = replace_once(source, marker, marker + "\n    g_DoNotCreateDataFiles = 1;")
    write(adapter, source)

    stream_header = main / "minwavertstream.h"
    source = read(stream_header)
    source = replace_once(source, "    ULONG                       m_ulContentId;",
                          "    ULONG                       m_ulContentId;\n    LONG                        m_srvProtected;")
    write(stream_header, source)

    stream = main / "minwavertstream.cpp"
    source = read(stream)
    source = replace_once(source, '#include "minwavertstream.h"',
                          '#include "minwavertstream.h"\n#include "SrvBridge.inl"')
    source = replace_once(source, "    m_ulContentId = 0;",
                          "    m_ulContentId = 0;\n    m_srvProtected = 0;")
    # Remove both the tone generator initialization and file recorder setup.
    begin = source.index("    if (m_bCapture)\n    {\n        ReadRegistrySettings();")
    end = source.index("    //\n    // Register this stream.", begin)
    source = source[:begin] + source[end:]
    # Both physical KS streams retain the sample's stereo geometry; the
    # application duplicates its mono PCM32 to the stereo native render pin.
    marker = "    m_pMiniport = reinterpret_cast<CMiniportWaveRT*>(Miniport_);"
    source = replace_once(source, marker,
        """    if (pWfEx->nSamplesPerSec != 48000 || pWfEx->nChannels != 2 ||
        pWfEx->wBitsPerSample != 32 || pWfEx->nBlockAlign != 8 ||
        pWfEx->nAvgBytesPerSec != 384000)
    {
        return STATUS_NO_MATCH;
    }

""" + marker)
    source = replace_once(source, "    // Since we just cancelled the notification timer,",
        "    g_srvBridge.stop(this);\n\n    // Since we just cancelled the notification timer,")
    # stop only after the sample's pause path has cancelled its timer and updated position.
    marker = "    m_KsState = State_;"
    source = replace_once(source, marker,
        """    if (State_ != KSSTATE_RUN)
    {
        g_srvBridge.stop(this);
    }

""" + marker)
    marker = "        case KSSTATE_RUN:\n            // Start DMA"
    source = replace_once(source, marker,
        """        case KSSTATE_RUN:
            if (!g_srvBridge.start(m_pMiniport->GetAdapterCommObj(), this, m_bCapture != FALSE))
            {
                return STATUS_DEVICE_BUSY;
            }
            // Start DMA""")
    source = replace_once(source,
        """        if (!g_DoNotCreateDataFiles)
        {
            // Read from buffer and write to a file.
            ReadBytes(ByteDisplacement);
        }""",
        """        // Transfer rendered PCM to the native capture stream, never to disk.
        ReadBytes(ByteDisplacement);""")

    # Replace the sample's two byte movers, preserving its position/notification
    # implementation for now. DMA offsets are frame aligned. Drop a whole stale
    # period on discontinuity rather than reread an old circular buffer.
    start = source.index("VOID CMiniportWaveRTStream::WriteBytes")
    end = source.index("//=============================================================================\n#pragma code_seg(\"PAGE\")", start)
    source = source[:start] + """VOID CMiniportWaveRTStream::WriteBytes(_In_ ULONG bytes)
{
    if (!bytes || !m_pDmaBuffer || !m_ulDmaBufferSize)
        return;
    const ULONG offset = static_cast<ULONG>(m_ullLinearPosition % m_ulDmaBufferSize);
    if (bytes > m_ulDmaBufferSize || bytes % SrvBridge::frameBytes ||
        offset % SrvBridge::frameBytes || m_ulDmaBufferSize % SrvBridge::frameBytes)
    {
        g_srvBridge.discontinuity(this);
        RtlZeroMemory(m_pDmaBuffer, m_ulDmaBufferSize);
        return;
    }
    const ULONG first = min(bytes, m_ulDmaBufferSize - offset);
    g_srvBridge.capture(this, m_pDmaBuffer + offset, first);
    if (bytes > first)
        g_srvBridge.capture(this, m_pDmaBuffer, bytes - first);
}

VOID CMiniportWaveRTStream::ReadBytes(_In_ ULONG bytes)
{
    if (!bytes || !m_pDmaBuffer || !m_ulDmaBufferSize)
        return;
    const ULONG offset = static_cast<ULONG>(m_ullLinearPosition % m_ulDmaBufferSize);
    if (bytes > m_ulDmaBufferSize || bytes % SrvBridge::frameBytes ||
        offset % SrvBridge::frameBytes || m_ulDmaBufferSize % SrvBridge::frameBytes)
    {
        g_srvBridge.discontinuity(this);
        return;
    }
    const bool protectedContent = InterlockedCompareExchange(&m_srvProtected, 0, 0) != 0;
    const ULONG first = min(bytes, m_ulDmaBufferSize - offset);
    g_srvBridge.render(this, m_pDmaBuffer + offset, first, protectedContent);
    if (bytes > first)
        g_srvBridge.render(this, m_pDmaBuffer, bytes - first, protectedContent);
}

""" + source[end:]
    # Conservative DRM behavior: do not bridge any nonzero content ID, even
    # if Windows would permit it. Clear queued PCM on a protection change.
    source = replace_once(source, "    m_ulContentId = contentId;",
        """    InterlockedExchange(&m_srvProtected, (contentId != 0 || !drmRights ||
        drmRights->CopyProtect) ? 1 : 0);
    g_srvBridge.discontinuity(this);
    m_ulContentId = contentId;""")
    source = replace_once(source, "    m_SaveData.Disable(drmRights->CopyProtect);",
                          "    // SRV never initializes or writes a sample audio recording.")
    if "m_ToneGenerator.GenerateSine(" in source or "m_SaveData.WriteData(" in source:
        raise RuntimeError("Unwanted sample audio path still present")
    write(stream, source)

    speaker = filters / "speakerwavtable.h"
    source = read(speaker)
    source = replace_once(source, "48000,\n                192000,\n                4,\n                16,",
                          "48000,\n                384000,\n                8,\n                32,")
    source = replace_once(source, "            16,\n            KSAUDIO_SPEAKER_STEREO,",
                          "            32,\n            KSAUDIO_SPEAKER_STEREO,")
    for bound in ("MIN", "MAX"):
        source, count = re.subn(rf"(#define SPEAKER_HOST_{bound}_BITS_PER_SAMPLE\s+)16\b",
                                r"\g<1>32", source)
        if count != 1:
            raise RuntimeError("Unexpected render format limits")
    write(speaker, source)

    # Accept ordinary default-mode capture as well as the sample RAW mode.
    mic = filters / "micarraywavtable.h"
    source = read(mic)
    source = replace_once(source,
        """        STATIC_AUDIO_SIGNALPROCESSINGMODE_RAW,
        &MicArrayPinSupportedDeviceFormats[0].DataFormat
    }""",
        """        STATIC_AUDIO_SIGNALPROCESSINGMODE_RAW,
        &MicArrayPinSupportedDeviceFormats[0].DataFormat
    },
    {
        STATIC_AUDIO_SIGNALPROCESSINGMODE_DEFAULT,
        &MicArrayPinSupportedDeviceFormats[0].DataFormat
    }""")
    write(mic, source)

    inf = main / "SimpleAudioSample.inx"
    source = read(inf)
    # Keep the internal render transport from becoming the user's default speakers.
    section = "[SIMPLEAUDIOSAMPLE.I.TopologySpeaker.AddReg]"
    start = source.index(section)
    end = source.index("\n[", start + len(section))
    block = source[start:end]
    association = r"HKR,EP\0,%PKEY_AudioEndpoint_Association%,,%KSNODETYPE_ANY%"
    block = replace_once(block, association, association + "\n" +
        r"HKR,EP\0,%PKEY_AudioDevice_NeverSetAsDefaultEndpoint%,0x00010001,0x00000107")
    source = source[:start] + block + source[end:]
    source = replace_once(source, "[Strings]", '[Strings]\nPKEY_AudioDevice_NeverSetAsDefaultEndpoint="{F3E80BEF-1723-4FF2-BCC4-7F83DC5E46D4},3"')
    source = source.replace("ROOT\\SimpleAudioSample", "ROOT\\SAMEROOMVOICE")
    source = re.sub(r"simpleaudiosample\.sys", "SameRoomVoiceAudio.sys", source, flags=re.I)
    source = source.replace("SimpleAudioSample.cat", "SameRoomVoiceAudio.cat")
    source = source.replace("AddService=SimpleAudioSample,", "AddService=SameRoomVoiceAudio,")
    source = source.replace("KmdfService = SimpleAudioSample,", "KmdfService = SameRoomVoiceAudio,")
    source = source.replace("TODO-Set-Provider", "SameRoomVoice").replace("TODO-Set-Manufacturer", "SameRoomVoice")
    source = source.replace("TODO-Set-Copyright", "SameRoomVoice; Microsoft sample under MS-PL")
    source = source.replace("Virtual Audio Device (WDM) - Simple Audio Sample Driver", "SameRoomVoice Audio Driver")
    source = source.replace("Virtual Audio Device (WDM) - Simple Audio Sample", "SameRoomVoice Audio")
    source = source.replace("Simple Audio Sample Wave Speaker", "SameRoomVoice Internal Render")
    source = source.replace("Simple Audio Sample Topology Speaker", "SameRoomVoice Internal Render")
    source = source.replace("Simple Audio Sample Wave Microphone Array - Front", "SameRoomVoice Microphone")
    source = source.replace("Simple Audio Sample Topology Microphone Array - Front", "SameRoomVoice Microphone")
    source = source.replace("Internal Microphone Array - Front", "SameRoomVoice Microphone")
    write(inf, source)
    inf.rename(main / "SameRoomVoiceAudio.inx")

    project = main / "Main.vcxproj"
    source = read(project).replace("<TargetName>SimpleAudioSample</TargetName>",
                                   "<TargetName>SameRoomVoiceAudio</TargetName>")
    # The pinned project discovers INX files with a wildcard. Renaming the
    # original file above is enough; do not require a literal filename reference.
    if 'Include="*.inx"' not in source:
        raise RuntimeError("Expected wildcard INX item in driver project")
    source = source.replace("<ClCompile>", "<ClCompile>\n      <LanguageStandard>stdcpp17</LanguageStandard>")
    write(project, source)
    resource = main / "SimpleAudioSample.rc"
    write(resource, read(resource).replace("SimpleAudioSample.sys", "SameRoomVoiceAudio.sys")
          .replace("Microsoft Virtual Simple Audio Sample Driver", "SameRoomVoice Audio Driver"))
    if not (root / "LICENSE").is_file():
        raise RuntimeError("Upstream license missing")
    print("Prepared experimental SameRoomVoice WaveRT source; not approved for installation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("upstream", type=Path)
    prepare(parser.parse_args().upstream.resolve())
