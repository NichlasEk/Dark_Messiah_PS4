#!/usr/bin/env python3
"""Exercise compressed VCS bounds, cursor semantics, and the player's shader profile."""
import hashlib,json,struct,sys,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'eutherport/browser'))
from vcs import decode_delta,combos
class VcsTest(unittest.TestCase):
 def test_cursor_and_literals(self):
  self.assertEqual(decode_delta(b'abcdefgh',b'\x82\x02\x02XY\x82\xfe'),b'cdXYcd')
  self.assertEqual(decode_delta(b'abcdefgh',b'\0\x03\0\x01\0'),b'bcd')
  self.assertEqual(decode_delta(b'abcdefgh',b'\x80\x03\x01\0'),b'bcd')
  self.assertEqual(decode_delta(b'',b'\x80\0\x03\0\0XYZ'),b'XYZ')
 def test_bounds(self):
  for data in [b'\0',b'\x80',b'\x81',b'\x81\xff',b'\x04ABC',b'\x80\0\0\0',b'\x80\0\0\0\x20']:
   with self.subTest(data=data),self.assertRaises(ValueError):decode_delta(b'abc',data)
  for data in [b'',struct.pack('<6I',3,0,0,0,0,0),struct.pack('<6I',2,1,0,0,0,0)]:
   with self.assertRaises(ValueError):list(combos(data))
 def test_original_profile(self):
  game=ROOT/'data/Dark Messiah Might and Magic Single Player'
  if not game.exists():self.skipTest('Private Steam fixture not available')
  profile=json.loads((ROOT/'eutherport/browser/shader-profile.json').read_text());count=0
  for source in profile['sources']:
   def read(name,offset,size):
    with (game/name).open('rb') as f:f.seek(offset);return f.read(size)
   data=read(source['preloadFile'],source['preloadOffset'],source['preloadSize'])+read(source['file'],source['offset'],source['size'])
   self.assertEqual(hashlib.sha256(data).hexdigest(),source['sha256'])
   wanted={x['combo']:x for x in source['shaders']}
   for i,code in combos(data):
    if i not in wanted:continue
    entry=wanted.pop(i);self.assertEqual(len(code),entry['size']);self.assertEqual(hashlib.sha256(code).hexdigest(),entry['sha256']);count+=1
   self.assertFalse(wanted)
  self.assertEqual(count,1773)
if __name__=='__main__':unittest.main()
