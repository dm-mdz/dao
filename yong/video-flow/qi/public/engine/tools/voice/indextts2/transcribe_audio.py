"""Local CPU transcription. Outputs are drafts, never silently approved labels."""
import argparse
import json
from pathlib import Path
from faster_whisper import WhisperModel

parser = argparse.ArgumentParser()
parser.add_argument('--source', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
parser.add_argument('--model', default='small')
args = parser.parse_args()
root = Path(__file__).resolve().parent
args.output.mkdir(parents=True, exist_ok=True)
model = WhisperModel(args.model, device='cpu', compute_type='int8', cpu_threads=6,
                     download_root=str(root/'cache'/'whisper'))
files = sorted(args.source.glob('*.wav'))
for path in files:
    target = args.output/(path.stem+'.json')
    if target.exists():
        print(f'Already transcribed {path.name}', flush=True)
        continue
    segments, info = model.transcribe(str(path), language='zh', beam_size=5,
        vad_filter=True, vad_parameters={'min_silence_duration_ms':400},
        condition_on_previous_text=False, word_timestamps=True,
        initial_prompt='以下是普通话口播，使用简体中文和正常标点。')
    records=[]
    for s in segments:
        records.append({'start':s.start,'end':s.end,'text':s.text.strip(),
            'avg_logprob':s.avg_logprob,'no_speech_prob':s.no_speech_prob,
            'words':[{'start':w.start,'end':w.end,'word':w.word,'probability':w.probability} for w in s.words or []]})
        print(f'{path.stem} [{s.start:.1f}-{s.end:.1f}] {s.text}',flush=True)
    target.write_text(json.dumps({'audio':str(path.resolve()),'language':info.language,
        'duration':info.duration,'transcription_status':'automatic_draft','segments':records},ensure_ascii=False,indent=2),encoding='utf-8')
    (args.output/(path.stem+'.txt')).write_text('\n'.join(f"[{r['start']:.2f}-{r['end']:.2f}] {r['text']}" for r in records),encoding='utf-8')
