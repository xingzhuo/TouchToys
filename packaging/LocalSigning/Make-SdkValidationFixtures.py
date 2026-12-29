"""Generate read-only SDK validation fixtures from the one trusted cache, never executable payloads."""
import hashlib,sys,warnings,zipfile
from pathlib import Path
src,out=map(Path,sys.argv[1:]);out.mkdir()
assert hashlib.sha256(src.read_bytes()).hexdigest().upper()=="5F5783658A200F83EA2ADDFD406E2303A901B27AD7C49B0347C34AEFCC21883D"
names=("makeappx.exe","signtool.exe","appxpackaging.dll","appxsip.dll","mssign32.dll","msisip.dll","opcservices.dll","wintrust.dll","Microsoft.Windows.Build.Appx.AppxPackaging.dll.manifest","Microsoft.Windows.Build.Appx.AppxSip.dll.manifest","Microsoft.Windows.Build.Appx.OpcServices.dll.manifest","Microsoft.Windows.Build.Signing.mssign32.dll.manifest","Microsoft.Windows.Build.Signing.wintrust.dll.manifest","signtool.exe.manifest")
with zipfile.ZipFile(src) as original:
    data={f"bin/10.0.26100.0/{a}/{n}":original.read(f"bin/10.0.26100.0/{a}/{n}") for a in ("x64","arm64") for n in names}
def write(name,values,extra=()):
    with warnings.catch_warnings():
        warnings.simplefilter("ignore",UserWarning)
        with zipfile.ZipFile(out/name,"x",compression=zipfile.ZIP_DEFLATED) as z:
            for n,d in values.items(): z.writestr(n,d)
            for n,d in extra: z.writestr(n,d)
write("repacked.nupkg",data,[("diagnostic.txt",b"other envelope")])
assert hashlib.sha256((out/"repacked.nupkg").read_bytes()).hexdigest()!=hashlib.sha256(src.read_bytes()).hexdigest()
for arch in ("x64","arm64"):
    target=f"bin/10.0.26100.0/{arch}/makeappx.exe"
    side=f"bin/10.0.26100.0/{arch}/signtool.exe.manifest"
    original=data[target]
    corrupt=bytearray(original);corrupt[-1]^=1
    write(f"{arch}-modified.nupkg",{**data,target:bytes(corrupt)})
    changed=bytearray(data[side]);changed[-1]^=1
    write(f"{arch}-manifest-modified.nupkg",{**data,side:bytes(changed)})
    write(f"{arch}-short.nupkg",{**data,target:original[:-1]})
    write(f"{arch}-missing.nupkg",{k:v for k,v in data.items() if k!=target})
    write(f"{arch}-duplicate.nupkg",data,[(target,original)])
    write(f"{arch}-case-duplicate.nupkg",data,[(target.upper(),original)])
    write(f"{arch}-slash-duplicate.nupkg",data,[(target+"/",b"")])
(out/"html.nupkg").write_bytes(b"<!doctype html><html>not a package</html>")
(out/"truncated.nupkg").write_bytes((out/"repacked.nupkg").read_bytes()[:5000])
print("SDK fixtures written, no executable data launched.")
