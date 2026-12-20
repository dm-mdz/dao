"""Attenuate non-speech gaps with Silero VAD and smooth gain transitions.

No time is deleted. Speech interiors are unchanged; edge padding protects consonants.
This is targeted pause attenuation, not a claim of perfect breath classification.
"""
import argparse
import json
import math
from pathlib import Path
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly
from scipy.ndimage import maximum_filter1d, binary_closing
from faster_whisper.vad import get_speech_timestamps, VadOptions

def quiet_unvoiced_gaps(audio_16k):
    """Find sustained quiet aperiodic regions separated from voiced syllables.

    The 80 ms guard around periodic/strong speech protects fricative onsets and tails.
    This also catches breaths that a speech VAD includes in a broad speech region.
    """
    hop, size = 160, 400
    padded=np.pad(audio_16k,(200,400))
    frames=np.lib.stride_tricks.sliding_window_view(padded,size)[::hop].copy()
    frames-=frames.mean(axis=1,keepdims=True)
    rms=np.sqrt(np.mean(frames*frames,axis=1))
    spectrum=np.fft.rfft(frames*np.hanning(size),n=1024,axis=1)
    acf=np.fft.irfft(np.abs(spectrum)**2,n=1024,axis=1)
    periodicity=np.max(acf[:,40:200],axis=1)/np.maximum(acf[:,0],1e-10)
    strong=(rms>10**(-25/20)) | ((periodicity>0.48)&(rms>10**(-43/20)))
    protected=maximum_filter1d(strong.astype('uint8'),size=17)>0
    candidate=(~protected)&(rms<10**(-28/20))
    candidate=binary_closing(candidate,structure=np.ones(3))
    edges=np.diff(np.pad(candidate.astype(int),(1,1)))
    starts=np.flatnonzero(edges==1)
    ends=np.flatnonzero(edges==-1)
    intervals=[]
    for start,end in zip(starts,ends):
        if end-start<8 or not np.any(rms[start:end]>10**(-60/20)):
            continue
        intervals.append((start*hop/16000,min(len(audio_16k)/16000,end*hop/16000)))
    protect_edges=np.diff(np.pad(protected.astype(int),(1,1)))
    protected_intervals=[(a*hop/16000,min(len(audio_16k)/16000,b*hop/16000))
        for a,b in zip(np.flatnonzero(protect_edges==1),np.flatnonzero(protect_edges==-1))]
    return intervals,protected_intervals

def process(source, target):
    source, target = Path(source), Path(target)
    audio, sr = sf.read(source, dtype='float32', always_2d=True)
    mono = audio.mean(axis=1)
    divisor = math.gcd(sr, 16000)
    detector_audio = resample_poly(mono, 16000//divisor, sr//divisor).astype('float32')
    segments = get_speech_timestamps(detector_audio, VadOptions(
        threshold=0.6, neg_threshold=0.42, min_speech_duration_ms=80,
        min_silence_duration_ms=100, speech_pad_ms=64))
    if not segments:
        raise RuntimeError(f'No speech detected in {source}')
    noise_regions, protected_intervals=quiet_unvoiced_gaps(detector_audio)
    # VAD can miss short words at a clip boundary. Strong or periodic speech
    # must remain at unity gain even if the VAD misses it.
    segments += [{'start':round(a*16000),'end':round(b*16000)} for a,b in protected_intervals]
    merged=[]
    for segment in sorted(segments,key=lambda item:item['start']):
        if merged and segment['start']<=merged[-1]['end']:
            merged[-1]['end']=max(merged[-1]['end'],segment['end'])
        else:
            merged.append(dict(segment))
    segments=merged
    floor = 10**(-42/20)
    gain = np.full(len(audio), floor, dtype='float32')
    fade = round(sr*0.020)
    intervals = []
    for segment in segments:
        start = max(0, round(segment['start']*sr/16000))
        end = min(len(audio), round(segment['end']*sr/16000))
        gain[start:end] = 1
        left, right = max(0,start-fade), min(len(audio),end+fade)
        if start>left:
            ramp = floor+(1-floor)*(0.5-0.5*np.cos(np.linspace(0,np.pi,start-left)))
            gain[left:start] = np.maximum(gain[left:start],ramp)
        if right>end:
            ramp = floor+(1-floor)*(0.5+0.5*np.cos(np.linspace(0,np.pi,right-end)))
            gain[end:right] = np.maximum(gain[end:right],ramp)
        intervals.append({'start':start/sr,'end':end/sr})
    for start_seconds,end_seconds in noise_regions:
        start=max(0,round(start_seconds*sr))
        end=min(len(audio),round(end_seconds*sr))
        ramp_size=min(fade,(end-start)//2)
        local=np.full(end-start,floor,dtype='float32')
        if ramp_size:
            local[:ramp_size]=floor+(1-floor)*(0.5+0.5*np.cos(np.linspace(0,np.pi,ramp_size)))
            local[-ramp_size:]=floor+(1-floor)*(0.5-0.5*np.cos(np.linspace(0,np.pi,ramp_size)))
        gain[start:end]=np.minimum(gain[start:end],local)
    cleaned = audio*gain[:,None]
    target.parent.mkdir(parents=True,exist_ok=True)
    sf.write(target,cleaned,sr,subtype='PCM_16')
    attenuated = gain<0.1
    audible = np.abs(mono)>0.0003
    report = {'source':str(source.resolve()),'output':str(target.resolve()),
        'sample_rate':sr,'duration_seconds':len(audio)/sr,'duration_change':0,
        'speech_regions':len(segments), 'attenuated_seconds':float(attenuated.sum()/sr),
        'audible_attenuated_seconds':float((attenuated & audible).sum()/sr),
        'gain_floor_db':-42,'speech_interiors_unchanged':bool(np.array_equal(audio[gain==1],cleaned[gain==1])),
        'finite':bool(np.isfinite(cleaned).all()),'speech_intervals':intervals,
        'quiet_unvoiced_regions':noise_regions}
    target.with_suffix('.debreath.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps({k:v for k,v in report.items() if k not in ('speech_intervals','quiet_unvoiced_regions')},ensure_ascii=False),flush=True)
    return report

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('source')
    parser.add_argument('output')
    args=parser.parse_args()
    process(args.source,args.output)
