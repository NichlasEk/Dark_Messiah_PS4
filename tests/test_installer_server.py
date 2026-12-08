#!/usr/bin/env python3
"""Private host E2E: resources, rejected bad input, resume, package assembly and saved data."""
import hashlib,http.client,json,os,subprocess,tempfile,time,urllib.parse
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];BUILD=ROOT/'build/eutherport';ASSETS=BUILD/'installer-files'
def sha(path):
 with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
 os.environ['DOTNET_BUNDLE_EXTRACT_BASE_DIR']=str(BUILD/'dotnet-cache')
 media=json.loads((ASSETS/'build/media.json').read_text());port=19248
 with tempfile.TemporaryDirectory(prefix='server-test-',dir=BUILD) as tmp:
  tmp=Path(tmp);data=tmp/'data';data.mkdir();output=tmp/'game.pkg'
  for rel in ['mm/cfg/config.cfg','mm/SAVE/player.sav']:
   p=data/rel;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b'preserve-player-data\n')
  with (BUILD/'host-e2e.log').open('w') as log:
   proc=subprocess.Popen([BUILD/'host/darkmessiah_installer',ASSETS,tmp/'work',data,output,str(port)],stdout=log,stderr=subprocess.STDOUT)
   def request(method,path,body=None,expected=200):
    c=http.client.HTTPConnection('127.0.0.1',port,timeout=300)
    try:
     c.request(method,path,body);r=c.getresponse();b=r.read();assert r.status==expected,(path,r.status,b[:300]);return b
    finally:c.close()
   try:
    for _ in range(100):
     if proc.poll() is not None:raise RuntimeError('Installer exited; inspect host-e2e.log')
     try:request('GET','/status');break
     except ConnectionRefusedError:time.sleep(.1)
    else:raise RuntimeError('Installer did not start')
    assert b'DARK' in request('GET','/')
    # Every packaged browser resource must be reachable and served intact.
    for p in (ASSETS/'build').iterdir():
     if p.is_file():assert hashlib.sha256(request('GET','/build/'+p.name)).hexdigest()==sha(p),p.name
    request('POST','/upload/eboot.bin',b'',409)
    request('POST','/upload/file?path=mm%2Fcfg%2Fconfig.cfg',b'wrong',400)
    request('POST','/progress?step=2&done=4&total=65',b'')
    request('POST','/progress?step=9&done=4&total=65',b'',400)
    sample='steam.inf';expected=media[sample];request('POST','/upload/file?path='+sample,b'!'*expected['size'],400)
    assert not (data/sample).exists() and not (data/(sample+'.part')).exists()
    for i,(name,entry) in enumerate(media.items(),1):
     query='?path='+urllib.parse.quote(name,safe='')
     if name.startswith('reconstructed/'):source=ROOT/'data/dll_analysis/reconstructed'/Path(name).name
     elif name=='dm-spirv-atlas1.pak':source=BUILD/'shaders-prepare-gcn/dm-spirv-ps4.pak'
     elif name=='dm-gcn-atlas1.pak':source=BUILD/'shaders-pack-gcn/dm-gcn.pak'
     else:source=ROOT/'data/Dark Messiah Might and Magic Single Player'/name
     if entry['size']>10*1024*1024:
      # Seed an existing file without copying GBs; /has still reads and hashes it.
      dest=data/name;dest.parent.mkdir(exist_ok=True,parents=True);os.link(source,dest)
     else:
      assert json.loads(request('GET','/has'+query))=={'has':False}
      request('POST','/upload/file'+query,source.read_bytes())
     assert json.loads(request('GET','/has'+query))=={'has':True}
     if i%20==0 or i==len(media):print(f'{i}/{len(media)} game files verified',flush=True)
    request('POST','/upload/eboot.bin',(BUILD/'tools/fixture/eboot.bin').read_bytes())
    proc.wait(timeout=20);assert proc.returncode==0
    assert sha(output)==sha(BUILD/'DarkMessiah-EutherPort-reference.pkg'),'Assembled PKG differs'
    subprocess.run(['/opt/openorbis/OpenOrbis/PS4Toolchain/bin/linux/PkgTool.Core','pkg_validate',output],check=True)
    for rel in ['mm/cfg/config.cfg','mm/SAVE/player.sav']:assert (data/rel).read_bytes()==b'preserve-player-data\n'
    print('PASS: all resources, invalid requests, hash-verified resume, preserved settings/saves, byte-identical assembled PKG')
   finally:
    if proc.poll() is None:proc.terminate();proc.wait(timeout=10)
if __name__=='__main__':main()
