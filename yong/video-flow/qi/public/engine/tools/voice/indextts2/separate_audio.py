"""Local music separation using the TorchAudio Hybrid Demucs checkpoint."""
import json
from pathlib import Path
import numpy as np
import soundfile as sf
import torch
import torchaudio

root=Path(__file__).resolve().parent
destination=root/'data'/'vocals'
destination.mkdir(parents=True,exist_ok=True)
torch.set_num_threads(6)
device=torch.device('cuda' if torch.cuda.is_available() else 'cpu')
bundle=torchaudio.pipelines.HDEMUCS_HIGH_MUSDB_PLUS
model=bundle.get_model().eval().to(device)
sr=bundle.sample_rate
reports=[]
for source in sorted((root/'data'/'raw').glob('*.wav')):
    target=destination/source.name
    if target.exists():
        print(f'Already separated {source.name}',flush=True)
        continue
    array,original_sr=sf.read(source,dtype='float32',always_2d=True)
    wav=torch.from_numpy(array.T.copy())
    if wav.shape[0]==1: wav=wav.repeat(2,1)
    if original_sr!=sr: wav=torchaudio.functional.resample(wav,original_sr,sr)
    mono=wav.mean(0)
    mean=mono.mean()
    std=mono.std().clamp_min(1e-6)
    normalized=(wav-mean)/std
    total=wav.shape[-1]
    chunk=sr*8
    stride=sr*6
    overlap=chunk-stride
    vocals=torch.zeros_like(wav)
    weight_sum=torch.zeros(total)
    vocal_index=model.sources.index('vocals')
    for start in range(0,total,stride):
        end=min(total,start+chunk)
        length=end-start
        segment=normalized[:,start:end]
        # Full-size padding keeps the final short fragment valid for the U-Net.
        padded=torch.nn.functional.pad(segment,(0,chunk-length))
        with torch.inference_mode():
            separated=model(padded.unsqueeze(0).to(device))[0,vocal_index,:,:length].cpu()
        weights=torch.ones(length)
        fade=min(overlap,length)
        if start>0: weights[:fade]*=torch.linspace(1e-4,1,fade)
        if end<total: weights[-fade:]*=torch.linspace(1,1e-4,fade)
        vocals[:,start:end]+=separated*weights
        weight_sum[start:end]+=weights
        print(f'{source.name}: {end/sr:.1f}/{total/sr:.1f} seconds',flush=True)
        if end==total: break
    assert bool((weight_sum>0).all()),'Uncovered audio samples'
    vocals=(vocals/weight_sum)*std+mean
    assert bool(torch.isfinite(vocals).all()),'Non-finite audio output'
    residual=wav-vocals
    def rms(x): return float(x.square().mean().sqrt())
    report={'source':str(source),'output':str(target),'seconds':total/sr,
        'original_rms':rms(wav),'estimated_vocal_rms':rms(vocals),
        'estimated_residual_rms':rms(residual),'status':'separated_requires_listening_review'}
    gain=min(1.,0.99/max(float(vocals.abs().max()),1e-8))
    report['output_gain']=gain
    sf.write(target,(vocals*gain).T.numpy(),sr,subtype='PCM_24')
    sf.write(destination/(source.stem+'_removed.flac'),residual.T.numpy(),sr,subtype='PCM_24')
    reports.append(report)
    (destination/(source.stem+'_report.json')).write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(f'Completed {source.name}',flush=True)
