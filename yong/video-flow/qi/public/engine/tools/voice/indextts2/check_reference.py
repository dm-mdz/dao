import json
import wave
from pathlib import Path
import numpy as np
root=Path(__file__).resolve().parent
def envelope(path):
    with wave.open(str(path),'rb') as wav:
        samples=np.frombuffer(wav.readframes(wav.getnframes()),dtype='<i2').astype(float)/32768
    block=160
    return np.sqrt(np.mean(samples[:len(samples)//block*block].reshape(-1,block)**2,axis=1))
source=envelope(root/'reference'/'source_mono.wav')
reference=envelope(root/'reference'/'archive_mono.wav')[:1000]
query=reference-reference.mean()
cross=np.correlate(source,query,mode='valid')
sums=np.convolve(source,np.ones(len(query)),mode='valid')
sq=np.convolve(source**2,np.ones(len(query)),mode='valid')
norm=np.sqrt(np.maximum(sq-sums*sums/len(query),1e-12))*np.linalg.norm(query)
score=cross/norm
offset=int(np.argmax(score))
report={'archive':'shi-v1-acceptance narration stem','matched_original':'20260908-094239.wav',
    'offset_seconds':offset*.01,'envelope_correlation':float(score[offset]),'method':'10 ms RMS envelope cross-correlation over first 10 seconds of archived narration'}
print(json.dumps(report,indent=2))
(root/'data'/'reference_archive'/'match_report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
