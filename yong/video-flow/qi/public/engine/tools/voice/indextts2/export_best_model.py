"""Export the best saved checkpoint by held-out semantic loss, without optimizer state."""
import argparse
import json
from pathlib import Path
import torch
from tensorboard.backend.event_processing.event_accumulator import EventAccumulator

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser()
parser.add_argument('--run', type=Path, required=True)
args = parser.parse_args()
run = args.run.resolve()
metrics = {}
for event in (run/'logs').rglob('events.out.tfevents.*'):
    accumulator = EventAccumulator(str(event))
    accumulator.Reload()
    for tag in ('val/text_loss','val/mel_loss','val/mel_top1'):
        for item in accumulator.Scalars(tag):
            metrics.setdefault(item.step, {})[tag] = item.value
candidates = [(values['val/mel_loss'], step) for step, values in metrics.items()
    if step>0 and (run/f'model_step{step}.pth').is_file()]
loss, step = min(candidates)
source = run/f'model_step{step}.pth'
checkpoint = torch.load(source, map_location='cpu', weights_only=False)
state = checkpoint['model']
assert all(torch.isfinite(v).all().item() for v in state.values() if v.is_floating_point())
base = torch.load(root/'trainer/checkpoints/gpt.pth', map_location='cpu', weights_only=True)
base = base.get('model', base)
key = 'gpt.h.0.attn.c_attn.weight'
delta = (state[key].float() - base[key].float()).abs()
assert delta.max().item()>0, 'Weights did not change during training'
unchanged_key = next(k for k in state if k.startswith('conditioning_encoder.') and k.endswith('weight'))
assert torch.equal(state[unchanged_key], base[unchanged_key]), 'Offloaded encoder unexpectedly changed'
destination = root/'models/user_voice_v1/gpt.pth'
destination.parent.mkdir(parents=True, exist_ok=True)
torch.save({'model': state}, destination)
selection = {'checkpoint': str(destination), 'source_checkpoint': str(source), 'step': step,
    'selection_rule': 'lowest held-out semantic loss among saved checkpoints',
    'metrics_by_step': metrics, 'sample_parameter_mean_absolute_change': delta.mean().item(),
    'all_finite': True, 'human_listening_review': 'pending'}
(root/'selected_model.json').write_text(json.dumps(selection,ensure_ascii=False,indent=2),encoding='utf-8')
print(json.dumps(selection, ensure_ascii=False, indent=2))
