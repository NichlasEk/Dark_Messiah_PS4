"""Desktop safety and FTP integration tests, using a local disposable FTP server."""
import hashlib,json,sys,tempfile,threading,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'eutherport/desktop'))
from core import Transfer,Cancelled,relative_path,assemble,digest
from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer

class DesktopTests(unittest.TestCase):
 def test_paths(self):
  for path in ('../save','/data/file','C:/file','mm/../../save','mm\\SAVE\\foo','foo\nDELE save'):
   with self.assertRaises(ValueError):relative_path(path)
 def test_package_failure_keeps_previous(self):
  with tempfile.TemporaryDirectory() as d:
   d=Path(d);(d/'recipe').write_bytes(b'bad');(d/'exe').write_bytes(b'example');(d/'out').write_bytes(b'previous')
   with self.assertRaises(ValueError):assemble(d/'recipe',d/'exe',d/'out')
   self.assertEqual((d/'out').read_bytes(),b'previous');self.assertFalse((d/'out.part').exists())
 def test_ftp_verified_resume_and_saves(self):
  with tempfile.TemporaryDirectory() as d:
   d=Path(d);remote=d/'remote';remote.mkdir();local=d/'local';local.mkdir()
   payload=b'EutherPort test content\0'*18000;(local/'game.dat').write_bytes(payload)
   save=remote/'data/darkmessiah/mm/SAVE/test.sav';save.parent.mkdir(parents=True);save.write_bytes(b'keep me')
   auth=DummyAuthorizer();auth.add_anonymous(str(remote),perm='elradfmwMT')
   uploads=[]
   class Handler(FTPHandler):
    def on_file_received(self,file):uploads.append(file)
   Handler.authorizer=auth
   server=FTPServer(('127.0.0.1',0),Handler);port=server.socket.getsockname()[1]
   thread=threading.Thread(target=server.serve_forever,kwargs={'timeout':.1},daemon=True);thread.start()
   transfer=Transfer();sha=hashlib.sha256(payload).hexdigest();dest='/data/darkmessiah/game.dat'
   try:
    with transfer.connect('127.0.0.1',port) as ftp:
     transfer.send(ftp,local/'game.dat',dest,len(payload),sha)
     self.assertEqual((remote/dest.lstrip('/')).read_bytes(),payload)
     transfer.send(ftp,local/'game.dat',dest,len(payload),sha);self.assertEqual(len(uploads),1)
     # Same length, wrong bytes must not pass resume verification.
     (remote/dest.lstrip('/')).write_bytes(b'X'*len(payload))
     transfer.send(ftp,local/'game.dat',dest,len(payload),sha);self.assertEqual(len(uploads),2)
     self.assertEqual(save.read_bytes(),b'keep me')
     transfer.cancel.set()
     with self.assertRaises(Cancelled):transfer.send(ftp,local/'game.dat',dest,len(payload),sha)
     self.assertEqual(save.read_bytes(),b'keep me')
    # Corrupted readback must never replace the old complete file.
    transfer=Transfer();transfer.remote_hash=lambda *a:'bad'
    (remote/dest.lstrip('/')).write_bytes(b'old working data')
    with transfer.connect('127.0.0.1',port) as ftp:
     with self.assertRaises(ValueError):transfer.send(ftp,local/'game.dat',dest,len(payload),sha)
    self.assertEqual((remote/dest.lstrip('/')).read_bytes(),b'old working data')
   finally:server.close_all();thread.join(2)
if __name__=='__main__':unittest.main()
