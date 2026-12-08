"""Assemble Windows x64 portable GUI from official runtimes and binary wheels.

Can run on Linux. Wine smoke testing is separate from Windows 11 validation.
"""
import argparse,hashlib,json,shutil,subprocess,sys,urllib.request,zipfile
from pathlib import Path
HERE=Path(__file__).resolve().parent;ROOT=HERE.parents[1]
ap=argparse.ArgumentParser();ap.add_argument('--bundle',required=True,type=Path);ap.add_argument('--output',type=Path,default=ROOT/'build/eutherport/desktop-dist');a=ap.parse_args()
a.output=a.output.resolve();downloads=a.output/'downloads';downloads.mkdir(parents=True,exist_ok=True)
app=a.output/'windows/EutherPort-Desktop';runtime=app/'runtime';runtime.mkdir(parents=True,exist_ok=True)
records={}
def download(url,name):
 p=downloads/name
 if not p.exists():
  print('Downloading',name,flush=True)
  with urllib.request.urlopen(url,timeout=60) as src,p.with_suffix(p.suffix+'.part').open('wb') as dst:shutil.copyfileobj(src,dst)
  p.with_suffix(p.suffix+'.part').replace(p)
 with p.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
 records[name]={'url':url,'sha256':sha};return p
version='3.14.11';name=f'python-{version}-embed-amd64.zip';py=download(f'https://www.python.org/ftp/python/{version}/{name}',name)
with zipfile.ZipFile(py) as z:z.extractall(runtime)
nodever='24.22.3';name=f'node-v{nodever}-win-x64.zip';base=f'https://nodejs.org/download/release/v{nodever}/'
node=download(base+name,name);sums=download(base+'SHASUMS256.txt','node-'+nodever+'-SHASUMS256.txt')
expected=next(line.split()[0] for line in sums.read_text().splitlines() if line.split()[-1]==name)
assert records[name]['sha256']==expected,'Node checksum mismatch'
with zipfile.ZipFile(node) as z:
 for source,dest in [(f'node-v{nodever}-win-x64/node.exe',app/'node.exe'),(f'node-v{nodever}-win-x64/LICENSE',app/'NODE-LICENSE.txt')]:dest.write_bytes(z.read(source))
wheels=downloads/'wheels';wheels.mkdir(exist_ok=True)
subprocess.run([sys.executable,'-m','pip','download','--dest',str(wheels),'--platform','win_amd64','--python-version','3.14','--implementation','cp','--abi','cp314','--only-binary=:all:',
 'PySide6-Essentials==6.12.1','PySide6-Addons==6.12.1','cryptography>=44,<50'],check=True)
site=runtime/'site-packages';site.mkdir(exist_ok=True)
for wheel in wheels.glob('*.whl'):
 with wheel.open('rb') as f:records[wheel.name]={'sha256':hashlib.file_digest(f,'sha256').hexdigest()}
 with zipfile.ZipFile(wheel) as z:z.extractall(site)
(runtime/'python314._pth').write_text('python314.zip\n.\nsite-packages\n../app\nimport site\n')
src=app/'app';src.mkdir(exist_ok=True)
for name in ['app.py','core.py','job.cjs','title.ttf','FONT-LICENSE.txt']:shutil.copy2(HERE/name,src/name)
shutil.copytree(HERE/'qml',src/'qml',dirs_exist_ok=True);shutil.copytree(a.bundle,app/'bundle',dirs_exist_ok=True)
shutil.copy2(HERE/'README.md',app/'README.md')
shutil.copy2(HERE/'THIRD-PARTY.md',app/'THIRD-PARTY.md')
# Build a minimal native launcher with LLVM; no Wine or Windows SDK is required.
libs=downloads/'launcher';libs.mkdir(exist_ok=True)
for lib,names in {'kernel32':['GetModuleFileNameW','CreateProcessW','CloseHandle','ExitProcess'],'user32':['MessageBoxW']}.items():
 definition=libs/(lib+'.def');definition.write_text('LIBRARY '+lib+'.dll\nEXPORTS\n'+'\n'.join(names)+'\n')
 subprocess.run(['llvm-dlltool','-m','i386:x86-64','-d',str(definition),'-l',str(libs/(lib+'.lib'))],check=True)
subprocess.run(['clang','--target=x86_64-pc-windows-msvc','-O2','-fno-stack-protector','-c',str(HERE/'launcher_windows.c'),'-o',str(libs/'launcher.obj')],check=True)
subprocess.run(['lld-link','/entry:main','/subsystem:windows','/nodefaultlib',str(libs/'launcher.obj'),str(libs/'kernel32.lib'),str(libs/'user32.lib'),'/out:'+str(app/'EutherPort.exe')],check=True)
(app/'runtime-sources.json').write_text(json.dumps(records,indent=2)+'\n')
archive=a.output/'EutherPort-Desktop-0.1-windows-x64.zip'
with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=3) as z:
 for file in sorted(app.rglob('*')):
  if file.is_file() and '__pycache__' not in file.parts:z.write(file,file.relative_to(app.parent))
with archive.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
archive.with_suffix('.zip.sha256').write_text(sha+'  '+archive.name+'\n');print(archive,sha)
