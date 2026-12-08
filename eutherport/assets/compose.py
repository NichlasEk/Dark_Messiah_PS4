#!/usr/bin/env python3
"""Blade & Mana: original four-channel PAL ProTracker score, synthesized samples.
Run this script, then openmpt123 --batch --output /tmp/blade.wav blade-and-mana.mod.
No samples or melodies are taken from the game.
"""
import math
import random
import struct
from pathlib import Path

rng = random.Random(0xE005)
samples = []

def sample(name, length, volume, wave):
    pcm = bytes(round(max(-1, min(1, wave(i, i / length))) * 120) & 255
                for i in range(length))
    samples.append((name.encode('ascii'), volume, pcm))

s = math.sin
tau = math.tau
sample('Runic iron bell', 16384, 37, lambda i,t: min(i/32,1)*math.exp(-5*t)*(
    .65*s(tau*i/32)+.23*s(tau*i/32*2.007)*math.exp(-3*t)+.12*s(tau*i/32*4.11)))
sample('Obsidian bass', 8192, 48, lambda i,t: min(i/40,1)*math.exp(-4*t)*(
    .8*s(tau*i/64)+.15*s(tau*i/32)+.05*s(tau*i/16)))
sample('Mana choir', 24576, 35, lambda i,t: min(i/900,1)*math.exp(-3*t)*(
    .45*s(tau*i/32)+.3*s(tau*i/32*1.004)+.15*s(tau*i/16)+.1*s(tau*i/32*3.003)))
sample('Gate drum', 5000, 62, lambda i,t: math.exp(-8*t)*s(105*t+18*(1-math.exp(-25*t))))
sample('Ash snare', 3000, 38, lambda i,t: math.exp(-9*t)*(.75*rng.uniform(-1,1)+.25*s(250*t)))
sample('Ember hat', 1200, 22, lambda i,t: rng.uniform(-1,1)*math.exp(-12*t))
patterns = bytearray(16*1024)
def note(p,r,c,ins,midi,fx=0,arg=0):
    period=round(3546894.6/(32*440*2**((midi-69)/12)))
    assert 113 <= period <= 856
    off=p*1024+r*16+c*4
    patterns[off:off+4]=bytes([(ins&0xf0)|(period>>8), period&255, (ins&15)<<4|fx, arg])
roots=[50,50,46,48,50,53,46,45,50,50,46,48,55,53,46,45]
# Four phrases: sparse invocation, rising pulse, full melody, descending return.
motifs=[(0,7,3,2,0,10,7,2),(0,3,7,12,10,7,5,3),
        (12,7,10,3,7,2,3,0),(7,5,3,2,0,2,7,11)]
for p,root in enumerate(roots):
    for bar in range(4):
        r=bar*16
        note(p,r,1,2,root+12,15 if p==bar==0 else 0,112 if p==bar==0 else 0)
        if p>=4: note(p,r+10,1,2,root+19)
        note(p,r,2,3,root+12+(3 if bar%2 else 7))
        for beat in (0,8): note(p,r+beat,3,4,50)
        for beat in (4,12): note(p,r+beat,3,5,60)
        if p>=4:
            for beat in (6,14): note(p,r+beat,3,6,72)
        for j,beat in enumerate((2,6,10,14)):
            if p>=4 or j%2==0:
                midi=min(82,root+12+motifs[p//4][(bar*2+j)%8])
                note(p,r+beat,0,1,midi)
header=bytearray(1084)
header[:12]=b'Blade & Mana'
for n,(name,volume,pcm) in enumerate(samples):
    off=20+30*n
    header[off:off+len(name)]=name
    header[off+22:off+30]=struct.pack('>HBBHH',len(pcm)//2,0,volume,0,1)
header[950:952]=bytes((16,0))
header[952:968]=bytes(range(16))
header[1080:1084]=b'M.K.'
Path(__file__).with_name('blade-and-mana.mod').write_bytes(header+patterns+b''.join(x[2] for x in samples))
