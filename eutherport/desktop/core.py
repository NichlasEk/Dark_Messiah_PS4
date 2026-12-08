"""Local build orchestration, package assembly and verified FTP delivery."""
from __future__ import annotations
import concurrent.futures, ftplib, hashlib, json, os, re, shutil, struct, subprocess, threading, time
from pathlib import Path, PurePosixPath
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

class Cancelled(Exception): pass

def digest(path):
    with Path(path).open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()

def matches(path, size, sha):
    p=Path(path)
    return p.is_file() and p.stat().st_size==int(size) and digest(p)==sha

def relative_path(name):
    p=PurePosixPath(name)
    if p.is_absolute() or not p.parts or any(x in ('.','..') for x in p.parts) or '\\' in name or ':' in name or any(ord(c)<32 for c in name):
        raise ValueError('Unsafe relative path')
    return p

def steam_folders():
    roots=[Path.home()/'.local/share/Steam',Path.home()/'.steam/steam']
    if os.name=='nt':
        roots.extend(Path(os.environ.get(e,'C:/Program Files (x86)'))/'Steam' for e in ('ProgramFiles(x86)','ProgramFiles'))
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,r'Software\Valve\Steam') as k: roots.append(Path(winreg.QueryValueEx(k,'SteamPath')[0]))
        except OSError: pass
    for root in list(roots):
        vdf=root/'steamapps/libraryfolders.vdf'
        if vdf.is_file():
            roots.extend(Path(p.replace('\\\\','\\')) for p in re.findall(r'"path"\s*"([^"]+)"',vdf.read_text(errors='replace')))
    result=[]
    for root in roots:
        folder=root/'steamapps/common/Dark Messiah Might and Magic Single Player'
        if (folder/'bin/engine.dll').is_file() and str(folder.resolve()) not in result: result.append(str(folder.resolve()))
    return result

def assemble(recipe, eboot, output, report=lambda *a:None, check=lambda:None):
    """Reinsert locally compiled FSELF into the existing, code-free PKG recipe."""
    output=Path(output); output.parent.mkdir(parents=True,exist_ok=True)
    temp=output.with_suffix(output.suffix+'.part')
    def exact(f,n):
        b=f.read(n)
        if len(b)!=n: raise ValueError('Truncated package input')
        return b
    try:
        with Path(recipe).open('rb') as src,Path(eboot).open('rb') as exe,temp.open('wb') as out:
            if exact(src,8)!=b'SCBWPKG1':raise ValueError('Unknown package recipe')
            total,pfs=struct.unpack('<QQ',exact(src,16)); expected=exact(src,32).hex();key=exact(src,32)
            if not 0<pfs<total or (total-pfs)%4096:raise ValueError('Invalid package geometry')
            pos=0;h=hashlib.sha256();used=False;last=0
            while pos<total:
                check();kind,length=struct.unpack('<BQ',exact(src,9))
                if kind not in (0,1) or not 0<length<=total-pos:raise ValueError('Invalid recipe span')
                if kind==1:
                    if used or pos<pfs or (pos-pfs)%4096:raise ValueError('Invalid executable span')
                    used=True
                left=length
                while left:
                    check();take=min(left,4096 if kind else 1048576)
                    block=exact(exe if kind else src,take)
                    if kind:
                        if pos+4096>total:raise ValueError('Invalid executable padding')
                        block=block.ljust(4096,b'\0');enc=Cipher(algorithms.AES(key),modes.XTS(((pos-pfs)//4096).to_bytes(16,'little'))).encryptor()
                        block=enc.update(block)+enc.finalize()
                    out.write(block);h.update(block);pos+=len(block);left-=take
                    if pos-last>=1048576:report('package',pos,total,'');last=pos
            if not used or src.read(1) or exe.read(1) or pos!=total or h.hexdigest()!=expected:raise ValueError('Package checksum mismatch')
        os.replace(temp,output)
        return expected
    except BaseException:
        temp.unlink(missing_ok=True);raise

class Builder:
    def __init__(self,bundle,cache,node,report=lambda *a:None,cancel=None,workers=1):
        self.bundle=Path(bundle).resolve();self.cache=Path(cache).resolve();self.node=str(node)
        self.report=report;self.cancel=cancel or threading.Event();self.workers=max(1,min(3,int(workers)))
        self.processes=set();self.guard=threading.Lock()
        self.runner=Path(__file__).with_name('job.cjs')
    def check(self):
        if self.cancel.is_set():raise Cancelled('Stopped; verified results are kept for resume.')
    def run_job(self,payload,dest):
        self.check();dest.mkdir(parents=True,exist_ok=True)
        request=dest/'request.json';request.write_text(json.dumps(payload))
        flags={'creationflags':subprocess.CREATE_NO_WINDOW} if os.name=='nt' else {}
        with subprocess.Popen([self.node,'--max-old-space-size=3072',str(self.runner),str(self.bundle),str(request),str(dest)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace',**flags) as p:
            with self.guard:self.processes.add(p)
            ok=False;tail=[]
            try:
                for line in p.stdout:
                    self.check();line=line.strip();tail.append(line);tail=tail[-12:]
                    try:event=json.loads(line)
                    except ValueError:continue
                    if event.get('type')=='progress':
                        d=event['detail'];self.report(str(d[0]),int(d[1]),int(d[2]),str(d[3]) if len(d)>3 else '')
                    if event.get('ok') is True:ok=True
                    if event.get('ok') is False:raise RuntimeError(event.get('error','Build worker failed'))
                if p.wait()!=0 or not ok:raise RuntimeError('\n'.join(tail)[-3000:] or 'Build worker failed')
            finally:
                if p.poll() is None:p.kill();p.wait()
                with self.guard:self.processes.discard(p)
    def stop(self):
        self.cancel.set()
        with self.guard:
            for p in self.processes:
                if p.poll() is None:p.kill()
    def read_json(self,name):return json.loads((self.bundle/'build'/name).read_text())
    def filemap(self,directory):return {p.relative_to(directory).as_posix():str(p) for p in directory.rglob('*') if p.is_file() and p.name!='request.json'}
    def build(self,game):
        game=Path(game).resolve();self.cache.mkdir(parents=True,exist_ok=True)
        manifest=json.loads((self.bundle/'bundle.json').read_text())
        for i,(name,entry) in enumerate(manifest.items()):
            self.check();relative_path(name)
            if not matches(self.bundle/name,entry['size'],entry['sha256']):raise ValueError('Tool bundle damaged: '+name)
            self.report('tools',i+1,len(manifest),name)
        # The entire clean tool manifest participates in cache invalidation.
        work=self.cache/digest(self.bundle/'bundle.json')[:24];work.mkdir(exist_ok=True)
        media=self.read_json('media.json')
        for i,(name,entry) in enumerate(media.items()):
            self.check();relative_path(name)
            if not entry.get('generated') and not matches(game/name,entry['size'],entry['sha']):raise ValueError('Missing or unsupported game file: '+name)
            self.report('verify',i+1,len(media),name)
        prepared=work/'prepared';self.run_job({'type':'prepare','game':str(game)},prepared)
        objects=work/'objects';objects.mkdir(exist_ok=True)
        rows=[line.split() for line in (self.bundle/'build/objects.tsv').read_text().splitlines() if line.strip()]
        missing=[]
        for i,(name,size,sha) in enumerate(rows):
            self.check();relative_path(name)
            if not matches(objects/name,size,sha):missing.append((name,size,sha))
            self.report('cache',i+1,len(rows),name)
        sources=work/'sources'
        if missing:
            checkpoint=work/'sources.json'
            source_names={'funcs.h','dispatch.c',*(f'chunk_{i:02}.c' for i in range(64))}
            try:
                saved=json.loads(checkpoint.read_text())
                reusable=set(saved)==source_names and all(matches(sources/name,entry['size'],entry['sha']) for name,entry in saved.items())
            except (OSError,ValueError,KeyError,TypeError):reusable=False
            if not reusable:
                self.report('translate',0,0,'')
                self.run_job({'type':'translate','modules':self.filemap(prepared/'modules')},sources)
                saved={name:{'size':(sources/name).stat().st_size,'sha':digest(sources/name)} for name in sorted(source_names)}
                temporary=checkpoint.with_suffix('.part');temporary.write_text(json.dumps(saved));os.replace(temporary,checkpoint)
            def compile_one(row):
                name,size,sha=row;unit=name.replace('.o','.c');dest=work/'compile'/name
                self.run_job({'type':'compile','unit':unit,'objName':name,'extraFiles':{'gen/funcs.h':str(sources/'funcs.h'),'gen/'+unit:str(sources/unit)}},dest)
                if not matches(dest/name,size,sha):raise ValueError('Compiler output mismatch: '+name)
                os.replace(dest/name,objects/name)
                return name
            self.report('compile',len(rows)-len(missing),len(rows),'')
            with concurrent.futures.ThreadPoolExecutor(max_workers=self.workers) as pool:
                jobs=[pool.submit(compile_one,row) for row in missing]
                for i,job in enumerate(concurrent.futures.as_completed(jobs)):
                    self.report('compile',len(rows)-len(missing)+i+1,len(rows),job.result())
        linked=work/'linked';size,sha=(self.bundle/'build/executable.tsv').read_text().split()
        if not matches(linked/'eboot.bin',size,sha):
            self.report('link',0,0,'');self.run_job({'type':'link','objects':{r[0]:str(objects/r[0]) for r in rows}},linked)
        if not matches(linked/'eboot.bin',size,sha):raise ValueError('Executable checksum mismatch')
        generated=prepared/'generated'
        if not all(matches(generated/name,entry['size'],entry['sha']) for name,entry in media.items() if entry.get('generated')):
            profile=self.read_json('shader-profile.json');vcs=work/'vcs';vcs.mkdir(exist_ok=True)
            for i,source in enumerate(profile['sources']):
                self.check();data=b''
                for file,off,n in [(source['preloadFile'],source['preloadOffset'],source['preloadSize']),(source['file'],source['offset'],source['size'])]:
                    relative_path(file)
                    with (game/file).open('rb') as f:f.seek(off);chunk=f.read(n)
                    if len(chunk)!=n:raise ValueError('Truncated shader archive')
                    data+=chunk
                if hashlib.sha256(data).hexdigest()!=source['sha256']:raise ValueError('Unsupported shader archive')
                (vcs/(str(i)+'.bin')).write_bytes(data)
            files={'vcs/'+p.name:str(p) for p in vcs.iterdir()}
            for phase in ['extract','glslang','patch','dedup','prepare-gcn','gcn','pack-gcn']:
                self.report('shader-'+phase,0,0,'');dest=work/('shader-'+phase)
                if phase in ('glslang','dedup','gcn'):
                    meta='gcn.json' if phase=='gcn' else 'metadata.json'
                    payload={'type':'shader-tool','phase':phase,'files':files,'metadata':json.loads(Path(files[meta]).read_text())}
                    keep=files[meta]
                else:payload={'type':'shader-python','files':files,'task':{'phase':phase,**({'sources':profile['sources']} if phase=='extract' else {})}}
                self.run_job(payload,dest);files=self.filemap(dest)
                if phase in ('glslang','dedup','gcn'):files[meta]=keep
                if phase=='prepare-gcn':shutil.copy2(dest/'dm-spirv-ps4.pak',generated/'dm-spirv-atlas1.pak')
                if phase=='pack-gcn':shutil.copy2(dest/'dm-gcn.pak',generated/'dm-gcn-atlas1.pak')
        for name,entry in media.items():
            if entry.get('generated') and not matches(generated/name,entry['size'],entry['sha']):raise ValueError('Generated file mismatch: '+name)
        output=work/'DarkMessiah-EutherPort-0.01.pkg';self.report('package',0,0,'')
        package_sha=assemble(self.bundle/'game.recipe',linked/'eboot.bin',output,self.report,self.check)
        result={'package':str(output),'package_sha256':package_sha,'game':str(game),'generated':str(generated),'media':media}
        (work/'result.json').write_text(json.dumps(result,indent=2));self.report('built',1,1,str(output));return result

class Transfer:
    def __init__(self,report=lambda *a:None,cancel=None):self.report=report;self.cancel=cancel or threading.Event()
    def check(self):
        if self.cancel.is_set():raise Cancelled('Transfer stopped; verified files can be reused.')
    def connect(self,host,port,user='anonymous',password=''):
        if not host or any(c in host for c in '/\r\n'):raise ValueError('Enter an IP address or hostname, without ftp://')
        f=ftplib.FTP();f.connect(host,int(port),timeout=20);f.login(user,password);f.voidcmd('TYPE I');return f
    def remote_hash(self,f,path,size):
        try:
            f.voidcmd('TYPE I')
            if f.size(path)!=size:return None
        except ftplib.error_perm as e:
            if str(e).startswith('550'):return None
            raise
        h=hashlib.sha256();count=0
        def receive(b):
            nonlocal count
            self.check();h.update(b);count+=len(b);self.report('ftp-check',count,size,path)
        f.retrbinary('RETR '+path,receive,262144)
        return h.hexdigest()
    def mkdirs(self,f,path):
        parts=PurePosixPath(path).parts;cur=''
        for part in parts[1:-1]:
            cur+='/'+part
            try:f.mkd(cur)
            except ftplib.error_perm:
                # Verify the directory exists; do not hide permission errors.
                old=f.pwd();f.cwd(cur);f.cwd(old)
    def send(self,f,source,dest,size,sha):
        self.check()
        if not matches(source,size,sha):raise ValueError('Local transfer input changed: '+str(source))
        if self.remote_hash(f,dest,size)==sha:return
        self.mkdirs(f,dest);temp=dest+'.eutherport-part'
        count=0
        def sent(b):
            nonlocal count
            self.check();count+=len(b);self.report('ftp-send',count,size,dest)
        with Path(source).open('rb') as src:f.storbinary('STOR '+temp,src,262144,sent)
        if self.remote_hash(f,temp,size)!=sha:raise ValueError('FTP readback mismatch: '+dest)
        # Rename after verification. Never delete an existing destination as fallback.
        f.rename(temp,dest)
    def deliver(self,result,host,port,user='anonymous',password=''):
        with self.connect(host,port,user,password) as f:
            items=list(result['media'].items())
            for i,(name,entry) in enumerate(items):
                relative_path(name)
                if name.lower().startswith(('mm/save/','mm/cfg/')):raise ValueError('Refusing to overwrite saves/settings')
                src=Path(result['generated'] if entry.get('generated') else result['game'])/name
                self.report('ftp-file',i+1,len(items)+1,name)
                self.send(f,src,'/data/darkmessiah/'+name,entry['size'],entry['sha'])
            pkg=Path(result['package']);self.send(f,pkg,'/data/pkg/'+pkg.name,pkg.stat().st_size,result['package_sha256'])
        self.report('delivered',1,1,'/data/pkg/'+pkg.name)
