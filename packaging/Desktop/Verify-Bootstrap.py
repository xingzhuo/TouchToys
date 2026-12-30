"""Inert process-local shared runtime probe. Never starts TouchToys or changes installed packages."""
import ctypes as C, pathlib, sys, struct
p=pathlib.Path(sys.argv[1]).resolve(); b=p.read_bytes(); off=struct.unpack_from('<I',b,60)[0]; assert struct.unpack_from('<H',b,off+4)[0]==0x8664, 'x64 fixture only'
get=C.windll.kernel32.GetCurrentPackageFullName; get.argtypes=[C.POINTER(C.c_uint32),C.c_wchar_p];get.restype=C.c_long
n=C.c_uint32(); before=get(C.byref(n),None);assert before==15700, f'expected unpackaged test process, got {before}'
# Official Bootstrap API with no UI/debug/failfast options. Runtime graph only.
dll=C.WinDLL(str(p),winmode=0x1100)
init=dll.MddBootstrapInitialize2;init.argtypes=[C.c_uint32,C.c_wchar_p,C.c_uint64,C.c_uint32];init.restype=C.c_long
shutdown=dll.MddBootstrapShutdown;shutdown.argtypes=[];shutdown.restype=None
v=(8000<<48)|(946<<32)|(1701<<16); hr=init(0x00010008,None,v,0)
if hr<0: raise RuntimeError(f'MddBootstrapInitialize2 failed HRESULT=0x{hr & 0xffffffff:08X}')
try:
 n=C.c_uint32(); after=get(C.byref(n),None);assert after==15700, f'bootstrap unexpectedly changed package identity: {after}'
 print('BOOTSTRAP_PASS x64 framework 1.8 min=8000.946.1701.0 ordinary unpackaged identity retained')
finally: shutdown()