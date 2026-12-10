"""Boot an isolated Windows Server 2025 evaluation guest with QEMU.

No networking, host filesystem passthrough, physical devices, host boot policy
changes, credentials, or repository secrets are available to the guest.
The serial result is a gate, not a substitute for a real device test.
"""
import argparse
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import sys
import time
import uuid
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
TEMPLATES = ROOT / "packaging/windows/vm-ci"

def run(*args):
    subprocess.run([str(a) for a in args], check=True)

def verify_guest_identity_and_resume(sock_path, vm, guest_uuid):
    """Check QEMU's UUID and machine entry-point type while CPUs are paused.

    Windows must still independently match the UUID in WMI with the marker
    on read-only answer media; this host preflight cannot replace that guard.
    """
    deadline = time.monotonic() + 30
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(10)
        while True:
            try:
                s.connect(str(sock_path))
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if vm.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("QEMU exited or timed out before identity preflight")
                time.sleep(0.1)
        with s.makefile("rwb", buffering=0) as stream:
            def response():
                line = stream.readline()
                if not line:
                    raise RuntimeError("QMP disconnected during identity preflight")
                return json.loads(line)

            if "QMP" not in response():
                raise RuntimeError("Missing QMP greeting")

            def execute(command, arguments=None):
                request = {"execute": command}
                if arguments is not None:
                    request["arguments"] = arguments
                stream.write(json.dumps(request).encode() + b"\n")
                while True:
                    reply = response()
                    if "error" in reply:
                        raise RuntimeError(f"QMP {command}: {reply['error']}")
                    if "return" in reply:
                        return reply["return"]

            execute("qmp_capabilities")
            reported = execute("query-uuid")["UUID"]
            entry_point = execute("qom-get", {
                "path": "/machine", "property": "smbios-entry-point-type"})
            if uuid.UUID(reported) != uuid.UUID(guest_uuid) or str(entry_point) != "32":
                raise RuntimeError("QEMU UUID or SMBIOS entry point did not match expected configuration")
            print("PASS: QEMU preflight UUID matches answer media; SMBIOS entry point=32", flush=True)
            execute("cont")


def screenshot(sock_path, output):
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(10)
            s.connect(str(sock_path))
            stream = s.makefile("rwb", buffering=0)
            stream.readline()
            for request in (
                {"execute": "qmp_capabilities"},
                {"execute": "screendump", "arguments": {"filename": str(output)}},
            ):
                stream.write(json.dumps(request).encode() + b"\n")
                while True:
                    response = json.loads(stream.readline())
                    if "return" in response or "error" in response:
                        break
    except (OSError, ValueError):
        pass

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=90*60)
    parser.add_argument("--mode", choices=("native", "vbcable"), default="native")
    parser.add_argument("--vendor-archive", type=Path)
    args = parser.parse_args()
    iso, package, work = (p.resolve() for p in (args.iso,args.package,args.work))
    if not iso.is_file() or not (package/"SHA256SUMS.txt").is_file():
        raise RuntimeError("Missing official installation ISO or signed main-build package")
    work.mkdir(parents=True, exist_ok=False)
    logs = work/"logs"
    logs.mkdir()
    if shutil.disk_usage(work).free < 22*1024**3:
        raise RuntimeError("Need at least 22 GiB free after downloading ISO")
    payload = work/"payload"
    payload.mkdir()
    shutil.copytree(package,payload/"package")
    templates = TEMPLATES
    if args.mode == "vbcable":
        import hashlib
        archive = args.vendor_archive.resolve() if args.vendor_archive else None
        if not archive or not archive.is_file() or archive.stat().st_size > 8*1024*1024:
            raise RuntimeError("Missing bounded official VB-CABLE archive")
        if hashlib.sha256(archive.read_bytes()).hexdigest() != "bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90":
            raise RuntimeError("Vendor archive hash mismatch")
        shutil.copyfile(archive, payload/"vendor.zip")
        templates = TEMPLATES/"vbcable"
        shutil.copyfile(TEMPLATES.parent/"ci-capture-consent.ps1", payload/"ci-capture-consent.ps1")
        shutil.copyfile(templates/"srv-guest-process.ps1", payload/"srv-guest-process.ps1")
    for name in ("srv-guest-bootstrap.ps1","srv-guest-test.ps1"):
        shutil.copyfile(templates/name,payload/name)
    guest_uuid = str(uuid.uuid4())
    (payload/"SRV-DISPOSABLE-GUEST.txt").write_text(
        guest_uuid + "\n" if args.mode == "vbcable" else "Disposable SameRoomVoice CI guest only\n",
        encoding="ascii")
    password = "Srv!" + secrets.token_hex(16) + "aA9"
    answer = (TEMPLATES/"Autounattend.xml.in").read_text().replace("@@PASSWORD@@",password)
    ET.fromstring(answer)
    (payload/"Autounattend.xml").write_text(answer,encoding="utf-8")
    answer_iso=work/"answer.iso"
    # ISO is read-only from the guest and contains no host tokens.
    run("genisoimage","-quiet","-J","-R","-V","SRV_CI","-o",answer_iso,payload)
    shutil.rmtree(payload)
    disk=work/"guest.qcow2"
    run("qemu-img","create","-f","qcow2",disk,"64G")
    qmp=work/"qmp.sock"
    serial=logs/"guest-serial.log"
    hostlog=logs/"qemu.log"
    kvm=os.access("/dev/kvm",os.R_OK|os.W_OK)
    accel="kvm" if kvm else "tcg,thread=multi"
    print("Guest acceleration:",accel,flush=True)
    # QEMU 8.1/8.2 default to a 64-bit SMBIOS 3.x entry point. Windows
    # booted by SeaBIOS may miss it entirely (upstream QEMU issue #2008),
    # returning BOCHS/BXPC and no usable UUID. Use the compatible 32-bit
    # entry point for this small isolated guest, not a relaxed identity guard.
    machine = "pc,smbios-entry-point-type=32" if args.mode == "vbcable" else "pc"
    cmd=[
        "qemu-system-x86_64","-machine",machine,"-accel",accel,
        "-cpu","host" if kvm else "max","-smp","4","-m","6144",
        "-drive",f"file={disk},format=qcow2,if=ide,index=0",
        "-drive",f"file={iso},format=raw,if=ide,index=2,media=cdrom,readonly=on",
        "-drive",f"file={answer_iso},format=raw,if=ide,index=3,media=cdrom,readonly=on",
        "-boot","order=c,once=d","-nic","none","-display","none","-vga","std",
        "-serial",f"file:{serial}","-monitor","none","-qmp",f"unix:{qmp},server=on,wait=off",
        "-no-user-config",
    ]
    if args.mode == "vbcable":
        cmd.extend(["-smbios", "type=1,manufacturer=QEMU,product=SRV-VBCABLE-CI",
                    "-uuid", guest_uuid, "-S"])
    deadline=time.monotonic()+args.timeout
    with hostlog.open("wb") as log:
        vm=subprocess.Popen(cmd,stdout=log,stderr=subprocess.STDOUT)
        result=None
        try:
            if args.mode == "vbcable":
                verify_guest_identity_and_resume(qmp, vm, guest_uuid)
            position=0
            pending=""
            next_status=0
            while time.monotonic()<deadline:
                if serial.exists():
                    with serial.open("rb") as stream:
                        stream.seek(position)
                        chunk=stream.read()
                        position=stream.tell()
                    pending+=chunk.decode("utf-8",errors="replace")
                    while "\n" in pending:
                        line,pending=pending.split("\n",1)
                        line=line.strip()
                        print(line,flush=True)
                        if line.startswith("SRV_RESULT:"):
                            result=line
                            break
                if result:
                    break
                if vm.poll() is not None:
                    raise RuntimeError(f"Guest exited without result ({vm.returncode})")
                if time.monotonic()>=next_status:
                    print("Guest running; awaiting serial test result",flush=True)
                    next_status=time.monotonic()+60
                time.sleep(3)
            if result is None:
                raise RuntimeError("Guest boot/setup/test timed out; inspect screenshot and serial log")
            if not result.startswith("SRV_RESULT: PASS "):
                raise RuntimeError(result)
            if args.mode == "vbcable" and result != "SRV_RESULT: PASS vbcable reboot, installed PCM round trip, repair and uninstall":
                raise RuntimeError("Missing explicit rebooted VB-CABLE integration result")
            print(result,flush=True)
        finally:
            if vm.poll() is None:
                screenshot(qmp,logs/"guest-screen.ppm")
                vm.terminate()
                try:
                    vm.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    vm.kill()
                    vm.wait()
            # Never publish the guest disk or the answer media/password.
            disk.unlink(missing_ok=True)
            answer_iso.unlink(missing_ok=True)

if __name__=="__main__":
    try:
        main()
    except Exception as error:
        print(f"VM validation failed: {error}",file=sys.stderr)
        sys.exit(1)
