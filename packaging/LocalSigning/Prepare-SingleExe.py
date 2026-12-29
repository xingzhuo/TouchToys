"""Create one architecture-specific, unsigned source payload for the embedded installer."""
import hashlib
import json
import os
import shutil
import stat
import struct
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree as ET

ARCH, STAGE, OUT, VERSION = sys.argv[1:]
MACHINE = {"x64": 0x8664, "arm64": 0xAA64}
ROLES = ("TouchToys.exe", "TouchToysCore.exe", "TouchToysWinUIBridge.dll", "TouchToysPanelGlassBridge.dll")
NAME = "8CA9F71E.TouchToys"
PUB = "CN=EC599339-544B-4974-8858-9D05DF6EEFC5"
S, O = Path(STAGE).resolve(strict=True), Path(OUT).resolve(strict=True)

def must(ok, msg):
    if not ok:
        raise ValueError(msg)
def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest().upper()
def pe(path):
    with path.open("rb") as stream:
        h = stream.read(64)
        must(len(h) == 64 and h[:2] == b"MZ", "Invalid PE file: " + path.name)
        stream.seek(struct.unpack_from("<I", h, 60)[0])
        h = stream.read(6)
        must(h[:4] == b"PE\0\0", "Invalid PE header: " + path.name)
        return struct.unpack_from("<H", h, 4)[0]
def regular(path):
    info = path.lstat()
    must(not path.is_symlink() and not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
         "Unexpected link/reparse input: " + str(path))
    return stat.S_ISREG(info.st_mode)
def manifest(path):
    root = ET.parse(path).getroot()
    ident = root.find("./{*}Identity").attrib
    must((ident["Name"], ident["Publisher"], ident["Version"], ident["ProcessorArchitecture"])
          == (NAME, PUB, VERSION, ARCH), "Invalid manifest identity")
    caps = {c.attrib["Name"] for c in root.find("./{*}Capabilities")}
    must("runFullTrust" in caps and "uiaccess" not in {c.casefold() for c in caps}, "Invalid package capabilities")
    apps = {a.attrib["Id"]: a for a in root.findall("./{*}Applications/{*}Application")}
    must(set(apps) == {"App", "Core"} and apps["App"].attrib["Executable"] == ROLES[0]
         and apps["Core"].attrib["Executable"] == ROLES[1]
         and apps["Core"].find("./{*}VisualElements").attrib.get("AppListEntry") == "none",
         "Primary/independent Core application entry incorrect")
def safe_path(name):
    parts = name.split("/")
    return len(name) < 235 and "\\" not in name and ":" not in name and all(
        p and p not in (".", "..") and not p.endswith((".", " ")) and
        not any(c in p for c in '<>?"|*') and all(ord(c) >= 32 for c in p) for p in parts
    )
def check_input(path):
    must(regular(path), "Not a regular file: " + str(path))
    name = path.relative_to(S).as_posix()
    must(safe_path(name), "Unsafe relative path: " + name)
    must(path.suffix.casefold() not in (".pfx", ".cer", ".p12", ".pem", ".key"), "Unexpected certificate or private material")
    must(name.casefold() not in ("appxsignature.p7x", "appxblockmap.xml", "[content_types].xml",
                                 "local-signer.sha256", "appxmetadata/codeintegrity.cat"),
         "Unexpected existing package signing material")
    return name

must(ARCH in MACHINE and S.is_dir() and O.is_dir() and O != S and not O.is_relative_to(S),
     "Unexpected architecture/output")
must(not getattr(S.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT, "Stage root link")
LEAN = ET.parse(S / "AppxManifest.xml").getroot().find("./{*}Dependencies/{*}PackageDependency") is not None
runtime_files = () if LEAN else ("coreclr.dll", "Microsoft.UI.Xaml.dll")
for n in (*ROLES, "TouchToys.dll", "resources.pri", "TouchToys.pri", "App.xbf", *runtime_files,
          "CHANGELOG.md", "Assets/TouchToys.ico", "AppxManifest.xml"):
    must((S / n).is_file(), "Missing required role: " + n)
for n in ROLES:
    must(pe(S / n) == MACHINE[ARCH], "Incorrect role architecture: " + n)
manifest(S / "AppxManifest.xml")
if LEAN:
    dep = ET.parse(S / "AppxManifest.xml").getroot().find("./{*}Dependencies/{*}PackageDependency").attrib
    must(dep == {"Name":"Microsoft.WindowsAppRuntime.1.8","Publisher":"CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US","MinVersion":"8000.946.1701.0"}, "Unexpected framework dependency")
    rc = json.loads((S / "TouchToys.runtimeconfig.json").read_text(encoding="utf-8-sig"))["runtimeOptions"]
    must("includedFrameworks" not in rc and any(f["name"]=="Microsoft.WindowsDesktop.App" and f["version"]=="8.0.23" for f in rc["frameworks"]), "Unexpected .NET framework requirement")
    must(not (S / "coreclr.dll").exists() and not (S / "Microsoft.UI.Xaml.dll").exists(), "Runtime unexpectedly bundled")

payload = O / (ARCH + "-payload.zip")
hashes, seen, total = {}, set(), 0
with zipfile.ZipFile(payload, "x", allowZip64=True) as z:
    for root, directories, files in os.walk(S, followlinks=False):
        for directory in directories:
            p = Path(root) / directory
            must(not p.is_symlink() and not getattr(p.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
                 "Unexpected directory link: " + str(p))
        for file in sorted(files):
            p = Path(root) / file
            name = check_input(p)
            must(name.casefold() not in seen, "Duplicate name: " + name)
            seen.add(name.casefold())
            total += p.stat().st_size
            must(total < 1500000000 and len(seen) < 15000, "Unexpected payload size/files")
            info = zipfile.ZipInfo(name, date_time=(2026, 12, 28, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            with p.open("rb") as f, z.open(info, "w") as g:
                digest = hashlib.sha256()
                while chunk := f.read(1024 * 1024):
                    digest.update(chunk)
                    g.write(chunk)
                hashes[name] = digest.hexdigest().upper()
with zipfile.ZipFile(payload) as z:
    must(len(z.infolist()) == len(hashes), "Payload file count mismatch")
    for name, digest in hashes.items():
        with z.open(name) as stream:
            must(hashlib.file_digest(stream, "sha256").hexdigest().upper() == digest,
                 "Payload entry CRC/hash mismatch: " + name)
        must(sha(S.joinpath(*name.split("/"))) == digest, "Source input changed during build: " + name)
pinned = sha(payload)
(O / "EmbeddedPins.cs").write_text(
    'static partial class Installer{\nconst string EmbeddedArch="' + ARCH +
    '";\nconst string EmbeddedSha="' + pinned + '";\nstatic readonly bool EmbeddedLean=' + str(LEAN).lower() + ';\n}\n', encoding="utf-8")
receipt = {"lean": LEAN, "arch": ARCH, "version": VERSION, "files": len(hashes), "uncompressedBytes": total,
           "payloadBytes": payload.stat().st_size, "payloadSha256": pinned,
           "roles": {n: hashes[n] for n in ROLES},
           "manifestSha256": hashes["AppxManifest.xml"]}
(O / "payload-receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
print(json.dumps(receipt))
