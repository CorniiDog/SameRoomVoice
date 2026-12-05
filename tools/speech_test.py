#!/usr/bin/env python3
"""Reproducible two-speaker synthetic test; requires eSpeak, NumPy, SciPy."""
import argparse, subprocess, pathlib, json, tempfile
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly, lfilter
p=argparse.ArgumentParser();p.add_argument('exe');p.add_argument('out');a=p.parse_args();out=pathlib.Path(a.out);out.mkdir(parents=True,exist_ok=True)
fs=48000; rng=np.random.default_rng(44)
def synth(text, voice, speed):
    with tempfile.TemporaryDirectory() as tmp:
        f=pathlib.Path(tmp)/'speech.wav';subprocess.run(['espeak','-v',voice,'-s',str(speed),'-w',str(f),text],check=True)
        rate,x=wavfile.read(f);g=np.gcd(rate,fs);x=resample_poly(x.astype(float),fs//g,rate//g);return x/(np.max(np.abs(x))+1e-9)*.55
A=synth('I am the local player. Please keep my voice clear. We are talking in the same room. I will now continue speaking during the test. This is the local player speaking again.','en-us',155)
B=synth('The second player is talking. This is a microphone reference signal. We are testing acoustic cross talk and adaptive filtering. The background speaker continues to talk while the other player is speaking.','en-us+f3',150)
N=fs*24
local=np.zeros(N);peer=np.zeros(N)
def insert(dst,src,t):
    i=int(t*fs);n=min(len(src),len(dst)-i);dst[i:i+n]+=src[:n]
# Reference-only calibration, then overlap, then local-only control.
insert(peer,B,0.5);insert(peer,B,11.0);insert(local,A,7.0);insert(local,A,18.0)
def path(x, taps):
    h=np.zeros(max(i for i,v in taps)+1)
    for i,v in taps:h[i]=v
    return lfilter(h,[1.0],x)
bleed=path(peer,[(96,.27),(151,.075),(277,-.035)]);cross=path(local,[(72,.12),(133,.03)])
noise=rng.normal(0,.0005,N);mic=local+bleed+noise;ref=peer+cross

def save(name,x):wavfile.write(out/name,fs,np.int16(np.clip(x,-.9999,.9999)*32768))
save('01_local_clean.wav',local);save('02_peer_clean.wav',peer);save('03_local_mixed.wav',mic);save('04_peer_reference.wav',ref)
subprocess.run([a.exe,str(out/'03_local_mixed.wav'),str(out/'04_peer_reference.wav'),str(out/'05_filtered.wav')],check=True)
_,filtered=wavfile.read(out/'05_filtered.wav');filtered=filtered.astype(float)/32768
# Per-region metrics use known synthetic source stems. No claim of physical-room results.
def db(a,b):return float(10*np.log10((np.sum(a*a)+1e-12)/(np.sum(b*b)+1e-12)))
def region(mask):
    return {'error_reduction_db':round(db((mic-local)[mask],(filtered-local)[mask]),2), 'input_error_rms':round(float(np.sqrt(np.mean((mic-local)[mask]**2))),6),'output_error_rms':round(float(np.sqrt(np.mean((filtered-local)[mask]**2))),6)}
t=np.arange(N)/fs; win=np.ones(480)/480
le=np.convolve(local**2,win,'same');be=np.convolve(bleed**2,win,'same')
peeronly=(t>2)&(le<1e-8)&(be>1e-6); overlap=(le>1e-5)&(be>1e-6); localonly=(le>1e-5)&(be<1e-8)
metrics={'scenario':'Synthetic 48 kHz eSpeak two speakers; fixed delay/reflection paths; peer microphone includes local bleed; ideal common clock and aligned frame boundaries.','peer_only':region(peeronly),'overlap':region(overlap),'local_only':region(localonly),'local_only_level_change_db':round(-db(local[localonly],filtered[localonly]),3),'duration_seconds':24,'limitations':'No physical microphones, live LAN, independent clocks, GUI, Windows driver or end-to-end latency tested.'}
(out/'metrics.json').write_text(json.dumps(metrics,indent=2));print(json.dumps(metrics,indent=2))
