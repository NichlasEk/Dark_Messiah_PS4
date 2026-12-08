"""Build a portable Linux directory with Qt, Python, Node and the clean bundle."""
import argparse,hashlib,shutil,subprocess,sys,tarfile
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
ap=argparse.ArgumentParser();ap.add_argument('--bundle',type=Path,required=True);ap.add_argument('--node',type=Path,required=True);ap.add_argument('--output',type=Path,default=ROOT/'build/eutherport/desktop-dist');a=ap.parse_args()
a.output=a.output.resolve();work=a.output/'work';dist=a.output/'linux'
subprocess.run([sys.executable,'-m','PyInstaller','--noconfirm','--clean','--windowed','--onedir','--name','EutherPort-Desktop',
 '--distpath',str(dist),'--workpath',str(work),'--specpath',str(work),
 '--add-data',str(HERE/'qml')+':qml','--add-data',str(HERE/'job.cjs')+':.','--add-data',str(HERE/'title.ttf')+':.','--add-data',str(HERE/'FONT-LICENSE.txt')+':.',
 '--hidden-import','PySide6.QtQuick','--hidden-import','PySide6.QtQuickControls2','--hidden-import','PySide6.QtMultimedia',str(HERE/'app.py')],check=True)
app=dist/'EutherPort-Desktop'
# Preserve dependency license texts alongside the dynamically replaceable Qt libraries.
import importlib.metadata
licenses=app/'licenses';licenses.mkdir(exist_ok=True)
for name in ['PySide6-Essentials','PySide6-Addons','shiboken6','cryptography','cffi','PyInstaller']:
    dep=importlib.metadata.distribution(name)
    for entry in dep.files or []:
        if 'license' in str(entry).lower() or 'copying' in str(entry).lower():
            source=Path(dep.locate_file(entry))
            if source.is_file():
                target=licenses/name/str(entry);target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source,target)
node_license=a.node.parent/'NODE-LICENSE.txt'
if not node_license.is_file():raise RuntimeError('Place NODE-LICENSE.txt beside the supplied Node binary')
shutil.copy2(node_license,licenses/'NODE-LICENSE.txt')
shutil.copytree(a.bundle,app/'bundle',dirs_exist_ok=True);shutil.copy2(a.node,app/'node');(app/'node').chmod(0o755)
shutil.copy2(HERE/'README.md',app/'README.md')
shutil.copy2(HERE/'THIRD-PARTY.md',app/'THIRD-PARTY.md')
archive=a.output/'EutherPort-Desktop-0.1-linux-x64.tar.gz'
with tarfile.open(archive,'w:gz',compresslevel=3) as tar:tar.add(app,arcname=app.name)
with archive.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
archive.with_suffix(archive.suffix+'.sha256').write_text(sha+'  '+archive.name+'\n');print(archive,sha)
