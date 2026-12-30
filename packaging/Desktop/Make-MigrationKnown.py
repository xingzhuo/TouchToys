import pathlib,sys,hashlib
out=pathlib.Path(sys.argv[1]); rows=set()
for arg in sys.argv[2:]:
 root=pathlib.Path(arg)
 if not root.is_dir(): raise ValueError(f'missing known build: {root}')
 for f in root.rglob('*'):
  if f.is_file():
   name=str(f.relative_to(root)).replace('/','\\');assert '\t' not in name and '\n' not in name
   rows.add((name,hashlib.sha256(f.read_bytes()).hexdigest().upper()))
out.write_text(''.join(f'{p}\t{h}\n' for p,h in sorted(rows)),encoding='utf-8')