"""Read-only extract exact embedded MSI bytes; never launch installer."""
import hashlib, pathlib, struct, sys, re
exe=pathlib.Path(sys.argv[1]); pin=pathlib.Path(sys.argv[2]).read_text(); out=pathlib.Path(sys.argv[3]); assert not out.exists()
b=exe.read_bytes(); u16=lambda o:struct.unpack_from('<H',b,o)[0];u32=lambda o:struct.unpack_from('<I',b,o)[0]
pe=u32(60); assert b[:2]==b'MZ' and b[pe:pe+4]==b'PE\0\0'; opt=pe+24; sections=u16(pe+6); sec=opt+u16(pe+20); dd=opt+(112 if u16(opt)==0x20b else 96)
def rva(v,n):
 for i in range(sections):
  o=sec+40*i;va=u32(o+12);size=u32(o+16);raw=u32(o+20)
  if va<=v and v+n<=va+size and raw+v-va+n<=len(b):return raw+v-va
 raise ValueError('unmapped resource')
cli=rva(u32(dd+14*8),72); resources=rva(u32(cli+24),u32(cli+28)); n=u32(resources); data=b[resources+4:resources+4+n]; assert len(data)==n and data[:8]==bytes.fromhex('D0CF11E0A1B11AE1')
sha=hashlib.sha256(data).hexdigest().upper(); assert sha==re.search(r'EmbeddedSha="([0-9A-F]+)"',pin).group(1) and n==int(re.search(r'EmbeddedSize=(\d+)L',pin).group(1));out.write_bytes(data);print(sha,n)