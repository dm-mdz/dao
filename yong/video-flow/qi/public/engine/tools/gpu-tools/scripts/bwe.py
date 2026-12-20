"""Bandwidth extension for 22.05 kHz TTS narration (AP-BWE, MIT).
Uses the 16k->48k model: the generated band replaces everything above ~7 kHz, the original stays below
(TTS output is already weak from 8 kHz and empty above 11 kHz). Usage: bwe.py in.wav out.wav [in2 out2 ...]"""
import json, sys, time, torch, soundfile as sf
import torchaudio.functional as aF
from common import THIRD, MODELS, pick_device, empty_cache

sys.path.insert(0, str(THIRD / 'AP-BWE'))
from env import AttrDict
from datasets.dataset import amp_pha_stft, amp_pha_istft
from models.model import APNet_BWE_Model

CK = MODELS / 'ap-bwe' / '16kto48k'
dev = pick_device()
h = AttrDict(json.load(open(CK / 'config.json')))
model = APNet_BWE_Model(h).to(dev)
model.load_state_dict(torch.load(CK / 'g_16kto48k', map_location='cpu', weights_only=True)['generator']); model.eval()


def crossover(lo, hi, sr, fc=7000, width=1200):
    n = lo.shape[-1]; L = torch.fft.rfft(lo); H = torch.fft.rfft(hi); f = torch.fft.rfftfreq(n, 1 / sr, device=lo.device)
    w = torch.clamp((f - (fc - width / 2)) / width, 0, 1); w = 0.5 - 0.5 * torch.cos(torch.pi * w)
    return torch.fft.irfft(L * (1 - w) + H * w, n=n)


def run(inp, out):
    d, sr = sf.read(inp, dtype='float32', always_2d=True); x = torch.from_numpy(d.mean(1))[None].to(dev)
    hr = aF.resample(x, sr, 48000)
    lr = aF.resample(aF.resample(x, sr, 16000), 16000, 48000)[:, :hr.shape[1]]
    with torch.no_grad():
        a, p, _ = amp_pha_stft(lr, h.n_fft, h.hop_size, h.win_size); ag, pg, _ = model(a, p)
        y = amp_pha_istft(ag, pg, h.n_fft, h.hop_size, h.win_size)[:, :hr.shape[1]]
    if y.shape[1] < hr.shape[1]: y = torch.nn.functional.pad(y, (0, hr.shape[1] - y.shape[1]))
    z = crossover(hr, y, 48000); pk = z.abs().max().item()
    if pk > 0.99: z = z * (0.99 / pk)
    sf.write(out, z.squeeze().cpu().numpy(), 48000, 'PCM_24')


if __name__ == '__main__':
    t0 = time.time(); a = sys.argv[1:]
    try:
        for i in range(0, len(a), 2): run(a[i], a[i + 1])
    finally:
        empty_cache(dev)
    print(f'{len(a)//2} files in {time.time()-t0:.1f}s on {dev}')
