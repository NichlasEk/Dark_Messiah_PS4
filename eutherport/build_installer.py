#!/usr/bin/env python3
"""Package the clean installer after WASM reference validation. Game inputs stay local."""
import argparse,gzip,hashlib,io,json,os,shutil,subprocess,sys,tarfile
import xml.etree.ElementTree as ET
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
from package_recipe import prepare
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'build/eutherport';TOOLS=OUT/'tools';APP=OUT/'installer-files'
SDK=Path(os.environ.get('OO_PS4_TOOLCHAIN','/opt/openorbis/OpenOrbis/PS4Toolchain'))
def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def tar(members,dest):
    buf=io.BytesIO()
    with tarfile.open(fileobj=buf,mode='w',format=tarfile.USTAR_FORMAT) as archive:
        for name,path in sorted(members.items()):
            data=path.read_bytes();info=tarfile.TarInfo(name);info.size=len(data);info.mode=0o644;info.mtime=0
            archive.addfile(info,io.BytesIO(data))
    dest.write_bytes(gzip.compress(buf.getvalue(),compresslevel=5,mtime=0))
def compress(src,dest):dest.write_bytes(gzip.compress(src.read_bytes(),compresslevel=5,mtime=0))
def copy(src,dest):dest.parent.mkdir(exist_ok=True,parents=True);shutil.copyfile(src,dest)
def package(stage,cid,title,version):
    tool=SDK/'bin/linux/PkgTool.Core'
    def run(*cmd):subprocess.run([str(x) for x in cmd],cwd=stage,check=True)
    sfo='sce_sys/param.sfo';run(tool,'sfo_new',sfo)
    for key,value in dict(APP_TYPE=1,ATTRIBUTE=0,DOWNLOAD_DATA_SIZE=0,SYSTEM_VER=0,APP_VER=version,VERSION=version,
                          CATEGORY='gd',CONTENT_ID=cid,TITLE_ID=cid[7:16],TITLE=title).items():
        integer=isinstance(value,int);size=4 if integer else dict(CONTENT_ID=48,TITLE_ID=12,TITLE=128,CATEGORY=4).get(key,8)
        run(tool,'sfo_setentry',sfo,key,'--type','Integer' if integer else 'Utf8','--maxsize',size,'--value',value)
    files=sorted(p.relative_to(stage).as_posix() for p in stage.rglob('*') if p.is_file())
    if any(p.endswith(('.gp4','.pkg')) for p in files):raise ValueError('Package staging directory is not clean')
    run(SDK/'bin/linux/create-gp4','-out','package.gp4','--content-id='+cid,'--files',' '.join(files))
    tree=ET.parse(stage/'package.gp4');root=tree.getroot().find('rootdir');root.clear()
    for file in files:
        cur=root
        for part in Path(file).parts[:-1]:
            child=next((x for x in cur if x.get('targ_name')==part),None)
            if child is None:child=ET.SubElement(cur,'dir',targ_name=part)
            cur=child
    ET.indent(tree);tree.write(stage/'package.gp4',encoding='utf-8',xml_declaration=True)
    run(tool,'pkg_build','package.gp4',OUT)
    pkg=OUT/(cid+'.pkg');run(tool,'pkg_validate',pkg);return pkg
def common(stage):
    (stage/'sce_sys/about').mkdir(parents=True,exist_ok=True);(stage/'sce_module').mkdir(exist_ok=True)
    sample=SDK/'samples/graphics'
    for name in ['libc.prx','libSceFios2.prx']:copy(sample/'sce_module'/name,stage/'sce_module'/name)
    copy(sample/'sce_sys/about/right.sprx',stage/'sce_sys/about/right.sprx')
    for source,name,size in [('icon-master.png','icon0.png',(512,512)),('pic1-master.png','pic1.png',(1920,1080))]:
        with Image.open(ROOT/'eutherport/assets'/source) as image:image.convert('RGB').resize(size,Image.Resampling.LANCZOS).save(stage/'sce_sys'/name)
def media_manifest(dest):
    game=ROOT/'data/Dark Messiah Might and Magic Single Player';entries={}
    # Configuration and saves belong to the player. Never upload our developer profile.
    paths={m['path'] for m in json.loads((ROOT/'eutherport/browser/modules.json').read_text())}
    paths.update(['bin/dxsupport.cfg','mm/gameinfo.txt','steam.inf'])
    for folder in ['vpks','mm/maps','mm/materials','mm/media','mm/resource','mm/scripts']:
        paths.update(str(p.relative_to(game)) for p in (game/folder).rglob('*') if p.is_file())
    for name in sorted(paths):
        p=game/name;entries[name]={'size':p.stat().st_size,'sha':sha(p)}
    profile=json.loads((ROOT/'eutherport/browser/restore-profile.json').read_text())
    for module in profile['modules']:
        name='reconstructed/'+Path(module['path']).stem+'_sll_reconstructed.dll'
        entries[name]={'size':module['size'],'sha':module['restoredSha256'],'generated':True}
    for name,path in [('dm-spirv-atlas1.pak',OUT/'shaders-prepare-gcn/dm-spirv-ps4.pak'),('dm-gcn-atlas1.pak',OUT/'shaders-pack-gcn/dm-gcn.pak')]:
        entries[name]={'size':path.stat().st_size,'sha':sha(path),'generated':True}
    (dest/'media.json').write_text(json.dumps(entries,indent=2)+'\n')
    (dest/'allowed.tsv').write_text(''.join(f'{v["size"]} {v["sha"]} {k}\n' for k,v in entries.items()))
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--provisioner',type=Path,default=Path('/run/media/nichlas/Kingston1TB/EutherPort/PS4/OrbisRecompProvisioner'))
    args=ap.parse_args();ep=args.provisioner.resolve(strict=True)
    os.environ['OO_PS4_TOOLCHAIN']=str(SDK);os.environ['DOTNET_BUNDLE_EXTRACT_BASE_DIR']=str(OUT/'dotnet-cache')
    for sub,extra in [('host',[]),('ps4',[f'-DCMAKE_TOOLCHAIN_FILE={ep}/cmake/OrbisToolchain.cmake'])]:
        subprocess.run(['cmake','-S',ROOT/'eutherport/installer','-B',OUT/sub,'-G','Ninja',f'-DEUTHERPORT_ROOT={ep}','-DCMAKE_BUILD_TYPE=Release',*extra],check=True)
        subprocess.run(['cmake','--build',OUT/sub,'--target','darkmessiah_installer','-j3'],check=True)
    reference=OUT/'reference-files'
    if reference.exists():shutil.rmtree(reference)
    reference.mkdir();common(reference);copy(TOOLS/'fixture/eboot.bin',reference/'eboot.bin')
    pkg=package(reference,'IV0000-DMMM00001_00-DARKMESSIAHRECOM','Dark Messiah · EutherPort','01.00')
    pkg=pkg.replace(OUT/'DarkMessiah-EutherPort-reference.pkg')
    prepare(pkg,TOOLS/'fixture/eboot.bin',TOOLS/'fixture/game.recipe')
    if APP.exists():shutil.rmtree(APP)
    APP.mkdir();common(APP);build=APP/'build';build.mkdir()
    copy(OUT/'ps4/app/eboot.bin',APP/'eboot.bin');copy(TOOLS/'fixture/game.recipe',APP/'game.recipe')
    for name in ['blade-and-mana.mod','music.ogg']:copy(ROOT/'eutherport/assets'/name,APP/name)
    for name in ['obsidian-gate.png','siege-cathedral.png','siege-enemies.png']:
        copy(ROOT/'eutherport/assets'/name,build/name)
    with Image.open(ROOT/'eutherport/assets/obsidian-gate.png') as art:
        frame=art.convert('RGB').resize((1280,720),Image.Resampling.LANCZOS);ink=ImageDraw.Draw(frame)
        for y,title,size,family in [(48,'E U T H E R P O R T',18,'Sans'),(78,'DARK MESSIAH',62,'Serif'),(153,'OF MIGHT & MAGIC',23,'Serif')]:
            ink.text((65,y),title,font=ImageFont.truetype('/usr/share/fonts/liberation/Liberation'+family+'-Regular.ttf',size),fill='#f8eaca',stroke_width=1,stroke_fill='#0b1713')
        (APP/'scene.bgra').write_bytes(frame.convert('RGBA').tobytes('raw','BGRA'))
    copy(ROOT/'eutherport/browser/site.html',APP/'site.html')
    for name in ['site.css','siege.css','siege.js','ui.js','pipeline.js','worker.js','hash.js','preflight.js','restore.js','restore-profile.json','shader-profile.json','modules.json']:
        copy(ROOT/'eutherport/browser'/name,build/name)
    for name in ['shared.js','fself.js','translator.js']:copy(TOOLS/name,build/name)
    for name in ['clang','lld','memfs','python.wasm','create-fself.wasm']:compress(TOOLS/name,build/(name+'.gz'))
    tar({k:Path(v) for k,v in json.loads((TOOLS/'headers.json').read_text()).items()},build/'headers.tar.gz')
    meta=json.loads((TOOLS/'link-args.json').read_text());members={p.name:p for p in (TOOLS/'link-inputs').iterdir()}
    if set(members)&set(meta['private_objs']):raise ValueError('Private game objects in clean runtime')
    tar(members,build/'link.tar.gz')
    (build/'pipeline.json.gz').write_bytes(gzip.compress(json.dumps(meta).encode(),mtime=0))
    helpers={n:ROOT/'tools'/n for n in ['lift_x86.py','x86_decode.py','lift_darkmessiah.py','dm_hotpaths.py']}
    helpers['translate.py']=ROOT/'eutherport/browser/translate.py';tar(helpers,build/'tools.tar.gz')
    shader={n:ROOT/'tools/d3d9-shaders'/n for n in ['d3d9sm.py','d3d9-vers-spirv.py']}
    shader.update({n:ROOT/'tools'/n for n in ['patch-spirv-ps4.py','spirv_cube_atlas.py']})
    shader.update({n:ROOT/'eutherport/shaders'/n for n in ['translate.py','pack.py']});shader['vcs.py']=ROOT/'eutherport/browser/vcs.py'
    tar(shader,build/'shader-tools.tar.gz')
    for name,path in [('glslang',OUT/'glslang-wasm/StandAlone/glslang'),('spirv-opt',OUT/'spirv-tools-wasm/tools/spirv-opt'),('psbc',OUT/'psbc')]:
        copy(path.with_suffix('.js'),build/(name+'.js'));compress(path.with_suffix('.wasm'),build/(name+'.wasm.gz'))
    copy(TOOLS/'objects.tsv',build/'objects.tsv');copy(TOOLS/'fixture/executable.tsv',build/'executable.tsv');media_manifest(build)
    shutil.copytree(ROOT/'eutherport/notices',APP/'notices')
    pkg=package(APP,'IV0000-EPRT00005_00-DMMMINSTALLER001','EutherPort Dark Messiah Installer','00.05')
    pkg=pkg.replace(OUT/'DarkMessiah-EutherPort-Installer-0.05.pkg')
    print(f'Installer: {pkg}\nSHA-256: {sha(pkg)}')
if __name__=='__main__':main()
