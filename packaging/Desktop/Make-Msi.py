import hashlib, pathlib, sys, uuid, xml.etree.ElementTree as X
stage=pathlib.Path(sys.argv[1]).resolve(); out=pathlib.Path(sys.argv[2]); arch=sys.argv[3]; version=sys.argv[4]; flavor=sys.argv[5] if len(sys.argv)>5 else "full"
assert arch in ('x64','arm64') and len(version.split('.'))==4
v=list(map(int,version.split('.'))); assert v[2]<655 and v[3]<100
msiver=f'{v[0]}.{v[1]}.{v[2]*100+v[3]}'
ns='http://wixtoolset.org/schemas/v4/wxs'; X.register_namespace('',ns)
def add(p,t,**a): return X.SubElement(p,'{'+ns+'}'+t,a)
def ident(prefix,name): return prefix+hashlib.sha256(name.encode()).hexdigest()[:30]
def guid(name): return str(uuid.uuid5(uuid.UUID('0a556ce8-b7fc-479d-9af3-c5f5fa08d553'),name))
root=X.Element('{'+ns+'}Wix'); pkg=add(root,'Package',Name='TouchToys',Manufacturer='TouchToys',Version=msiver,Language='1033',UpgradeCode=guid('desktop-upgrade'),ProductCode=guid('product:'+arch+':'+version+(':'+flavor if flavor!='full' else '')),Scope='perMachine',InstallerVersion='500')
add(pkg,'MajorUpgrade',Schedule='afterInstallInitialize',DowngradeErrorMessage='A newer TouchToys desktop version is already installed.')
if flavor.startswith('shared'):
 same=add(pkg,'Upgrade',Id=guid('desktop-upgrade'));add(same,'UpgradeVersion',Minimum=msiver,Maximum=msiver,IncludeMinimum='yes',IncludeMaximum='yes',OnlyDetect='yes',Property='TT_SAMEVERSION')
 add(pkg,'Launch',Condition='Installed OR NOT TT_SAMEVERSION',Message='Uninstall the same version of TouchToys before switching package variants.')
add(pkg,'MediaTemplate',EmbedCab='yes',CompressionLevel='high')
# Read authoritative 64-bit operating-system registry instead of the
# compatibility-shimmed MSI VersionNT/WindowsBuild fields. MSI Summary
# Template still independently enforces exact target processor architecture.
osbuild=add(pkg,'Property',Id='TT_OSBUILD')
add(osbuild,'RegistrySearch',Id='TouchToysWindowsBuild',Root='HKLM',Key=r'SOFTWARE\Microsoft\Windows NT\CurrentVersion',Name='CurrentBuildNumber',Type='raw',Bitness='always64')
add(pkg,'Launch',Condition='Installed OR (TT_OSBUILD AND TT_OSBUILD >= 19041)',Message='TouchToys requires Windows 10 version 2004 (build 19041) or later.')
add(pkg,'Property',Id='MSIRESTARTMANAGERCONTROL',Value='DisableShutdown')
add(pkg,'Property',Id='ARPNOMODIFY',Value='1')
pf=add(pkg,'StandardDirectory',Id='ProgramFiles64Folder'); install=add(pf,'Directory',Id='TOUCHTOYSROOT',Name='TouchToys'); add(pkg,'StandardDirectory',Id='ProgramMenuFolder')
feature=add(pkg,'Feature',Id='Complete',Title='TouchToys',Level='1'); dirs={pathlib.Path('.'):install}
def directory(p):
 if p not in dirs: dirs[p]=add(directory(p.parent),'Directory',Id=ident('D',str(p).lower()),Name=p.name)
 return dirs[p]
roles=('TouchToys.exe','TouchToysCore.exe'); pin=stage/'desktop-pair.sha256'; pin.write_bytes(''.join(hashlib.sha256((stage/r).read_bytes()).hexdigest().upper() for r in roles).encode('ascii'))
for f in sorted(stage.rglob('*')):
 if not f.is_file(): continue
 p=f.relative_to(stage); k=str(p).lower(); c=add(directory(p.parent),'Component',Id=ident('C',k),Guid=guid('file:'+arch+':'+k),Bitness='always64'); file=add(c,'File',Id=ident('F',k),Source=str(f),KeyPath='yes'); add(feature,'ComponentRef',Id=c.attrib['Id'])
 if p.as_posix()=='TouchToys.exe':
  shortcut=add(file,'Shortcut',Id='TouchToysStart',Directory='ProgramMenuFolder',Name='TouchToys',WorkingDirectory='TOUCHTOYSROOT',Arguments='--settings');add(shortcut,'ShortcutProperty',Key='System.AppUserModel.ID',Value='TouchToys.Desktop')
  add(c,'RegistryValue',Root='HKLM',Key=r'SOFTWARE\Classes\touchtoys',Value='URL:TouchToys',Type='string'); add(c,'RegistryValue',Root='HKLM',Key=r'SOFTWARE\Classes\touchtoys',Name='URL Protocol',Value='',Type='string'); add(c,'RegistryValue',Root='HKLM',Key=r'SOFTWARE\Classes\touchtoys\shell\open\command',Value='"[#'+file.attrib['Id']+']" --uri "%1"',Type='string')
  add(c,'RegistryValue',Root='HKLM',Key=r'SOFTWARE\TouchToys\Desktop',Name='Version',Value=version,Type='string'); add(c,'RegistryValue',Root='HKLM',Key=r'SOFTWARE\TouchToys\Desktop',Name='Architecture',Value=arch,Type='string')
X.indent(root); X.ElementTree(root).write(out,encoding='utf-8',xml_declaration=True)