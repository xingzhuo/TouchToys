"""Verify exact CLR embedded ZIP bytes from a final executable; optionally make a corrupt test copy."""
import hashlib
import json
import shutil
import struct
import sys
from pathlib import Path

exe = Path(sys.argv[1])
expected = Path(sys.argv[2])
tamper = Path(sys.argv[3]) if len(sys.argv) > 3 else None

def require(ok, text):
    if not ok: raise ValueError(text)
def hash_part(stream, length):
    digest = hashlib.sha256()
    while length:
        chunk = stream.read(min(length, 1024 * 1024))
        require(bool(chunk), "Unexpected file end")
        digest.update(chunk)
        length -= len(chunk)
    return digest.hexdigest().upper()
with exe.open("rb") as stream:
    def u16(): return struct.unpack("<H", stream.read(2))[0]
    def u32(): return struct.unpack("<I", stream.read(4))[0]
    stream.seek(0x3C); pe = u32()
    stream.seek(pe); require(u32() == 0x4550, "Not a PE")
    machine, sections = u16(), u16()
    stream.seek(pe + 20); optional_size = u16()
    opt = pe + 24; stream.seek(opt)
    magic = u16()
    require(magic in (0x10B, 0x20B), "Bad optional header")
    directory = opt + (96 if magic == 0x10B else 112)
    stream.seek(directory + 14 * 8)
    cor, cor_size = u32(), u32()
    require(cor and cor_size >= 72, "No CLR header")
    ranges = []
    for n in range(sections):
        stream.seek(opt + optional_size + n * 40 + 8)
        vs, va, raw_size, raw_pointer = u32(), u32(), u32(), u32()
        ranges.append((va, raw_size, raw_pointer))
    def rva(value, size):
        for va, raw_size, raw in ranges:
            if va <= value and value + size <= va + raw_size:
                result = raw + value - va
                require(result + size <= exe.stat().st_size, "RVA beyond end")
                return result
        raise ValueError("Unmapped CLR RVA")
    stream.seek(rva(cor, 72) + 24)
    resource, size = u32(), u32()
    require(size >= 4, "No embedded payload")
    start = rva(resource, size)
    stream.seek(start)
    payload_size = u32()
    require(size - 4 >= payload_size == expected.stat().st_size, "Embedded size does not match")
    digest = hash_part(stream, payload_size)
with expected.open("rb") as stream:
    require(hash_part(stream, payload_size) == digest, "Embedded SHA-256 does not match source")
result = {"machine": hex(machine), "embeddedOffset": start + 4, "payloadBytes": payload_size,
          "payloadSha256": digest}
if tamper:
    require(not tamper.exists() and tamper.resolve() != exe.resolve(), "Refusing overwrite")
    shutil.copyfile(exe, tamper)
    with tamper.open("r+b") as stream:
        offset = start + 4 + payload_size // 2
        stream.seek(offset); old = stream.read(1)
        stream.seek(offset); stream.write(bytes([old[0] ^ 1]))
    result["testTamperedFile"] = str(tamper)
    result["testTamperedOffset"] = offset
print(json.dumps(result))
