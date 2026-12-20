"""Conservative sentence selections from the two original takes.

Labels were compared across local ASR drafts and corrected for clear homophones.
This is not a claim of human listening review. Sources are never modified.
"""
import json
from pathlib import Path
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

root = Path(__file__).resolve().parent
out = root/'data/recordings_v1'
(out/'clips').mkdir(parents=True, exist_ok=True)
# take | content group | start | end | spoken label
# Entire content groups stay together across both takes in the train/val split.
selections = '''
1|letters|40.56|45.98|这些字母到底有什么魔力？先替他们说句公道话。
1|versions|45.98|51.44|产品确实得分版本，有的屏幕大一点，有的拍照强一点。
1|versions|51.44|57.34|有一套熟悉的叫法，大家容易认，品牌也省得每一代都从头介绍。
1|cup|71.48|76.66|就像奶茶都叫大杯，换一家店，杯子可不一定一样大。
1|configuration|84.02|87.16|还得看具体配置和实际表现。
1|price_intro|94.85|99.75|名字认明白了，接下来那张价格表才开始让人纠结。
1|price_intro|99.75|106.35|咱举个虚构的例子，基础款三千，升级款三千五百，镜头和电池都好一点。
1|price_gap|129.14|132.06|多出来这五百块我用得上吗？
1|top_model|133.70|139.08|这时候旁边再摆一台五千块的顶配，镜头和电池又上了一档。
1|top_model|139.08|143.06|五千有点下不去手，回头再看看三千五百那台。
1|middle|143.88|149.06|好像还行，比基础款好，又没有顶配那么贵，不就多五百吗？
1|only|149.06|153.86|你发现没有，刚才还是多五百，现在变成了才多五百。
1|only|153.86|157.96|钱一分没少，那个才字自己长出来了。
1|reposition|157.96|161.56|三千五百那台一分钱没降，配置也没动。
1|reposition|161.56|166.56|它只是从两台里面贵的那台，变成了三台里面折中的那台。
1|choice|166.56|169.72|这时候心里的那套话就顺了起来。
1|choice|175.54|180.28|最便宜的怕不够，最贵的下不去手，选中间总不会错吧？
1|compromise|192.60|197.28|消费者研究里有个折中效应，在一些选择场景里。
1|compromise|197.28|201.38|一个选项成了折中的那一个，就可能更容易被选中。
1|expensive|201.38|207.12|所以，贵的那台除了自己卖，还可能让旁边的那台显得更划算。
1|fit|208.36|213.76|但先别急，商品表上的中间，只说明它夹在另两款之间。
1|fit|213.76|216.42|可没保证它正好适合你。
1|daily|216.52|222.46|它知道你一天拍几张照片吗？知道你还没下班，手机就先没电下班了吗？
1|comparison|224.48|230.68|原来拿手机跟自己的生活比，后来变成了拿一台手机跟另外两台比。
1|comparison|231.09|236.65|对我够不够用，悄悄变成了比他们差不差。你这么一想就明白了。
1|names|236.65|241.67|哪怕把英文全换成大杯超大杯，只要还是摆在一起比较。
1|names|241.67|244.35|同样的纠结照样可能发生。
1|caveat|244.45|250.03|当然，这不等于每个品牌都在设局，更不等于买顶配就是交智商税。
1|needs|255.31|262.05|需要大屏、长续航，或者真需要更好的镜头，当然要升级。
1|reason|286.22|289.88|那怎么知道这笔钱该不该加？先问自己一句。
1|reason|289.88|294.10|我这次换手机，到底是受够了它哪一点？
1|battery|300.71|306.43|下午四点就得满世界找插座，那就重点看实际续航。
1|storage|311.62|317.38|拍张照片还得先删半天东西，那就看容量，也看看自己的存储习惯。
1|solution|352.59|354.57|问题找到了，再回去看。
1|solution|361.75|367.89|解决不了，也不用光因为旁边摆了台更贵的，就觉得自己占了便宜。
1|solution|369.46|374.68|也不用光因为旁边摆了台更贵的，就觉得自己占了便宜。
1|final_price|381.47|386.23|再看刚才那台三千五百的手机，你要问的就更清楚了。
1|final_fit|398.88|403.96|它是真的更适合我，还是被旁边的那台衬得更划算？
1|closing|404.34|407.98|开头那节英语课，到这可以下课了。
1|closing|407.98|413.70|产品分几档是厂商的事，你需要哪一档，得让自己的生活说了算。
1|question|413.70|418.74|你上一次再加点买来的升级，后来真用得上了吗？
2|letters|31.28|35.74|这些字母到底有什么魔力？先替他们说句公道话。
2|versions|35.74|40.84|产品确实得分版本，有的屏幕更大一点，有的拍照强一点。
2|versions|40.84|43.50|用一套熟悉的叫法，大家容易认。
2|versions|52.64|55.50|品牌也省得每一代都从头介绍。
2|cup|60.96|65.72|就像奶茶都叫大杯，换一家店，杯子可不一定一样大。
2|configuration|70.76|74.54|所以开头那道英语题，光查字典可解不出来。
2|configuration|74.54|77.68|还得看具体配置和实际表现。
2|price_intro|88.83|93.09|名字认明白了，接下来那张价格表才开始让人纠结。
2|price_intro|99.68|104.36|基础款三千，升级款三千五百，镜头和电池都好一点。
2|price_gap|104.36|108.66|只摆这两台，你可能会想，多出来五百块我用得上吗？
2|top_model|118.22|123.56|这时候旁边再摆一台五千块的顶配，镜头和电池又上了一个档。
2|top_model|123.56|127.56|五千有点下不了手，回头再看三千五百那台。
2|middle|142.21|146.99|回头再看三千五百那台，这个好像还行，比基础款好。
2|middle|146.99|150.05|又没顶配那么贵，不就多五百吗？
2|only|150.05|154.61|你发现没有，刚才还是多花五百，现在变成了才多五百。
2|only|154.61|158.65|钱一分没少，那个才字自己长出来了。
2|reposition|158.65|162.05|三千五那台一分钱没降，配置也没动。
2|reposition|162.05|167.43|它只是从两台里面贵的那台，变成了三台里面折中的那台。
2|choice|170.21|173.05|这时候心里那套话就顺起来了。
2|choice|173.05|177.67|最便宜的怕不够，最贵的下不了手，选中间总不会错吧？
2|compromise|187.02|191.04|消费者研究里有一个折中效应，在一些场景里。
2|expensive|211.35|216.45|所以，贵的那台除了自己卖，还可能让旁边那台显得更划算。
2|fit|232.63|238.03|但先别急，商品表的中间只说明它夹在另外两款之间。
2|fit|242.73|245.39|可没保证它正好适合你。
2|daily|245.39|251.27|它知道你一天拍几张照片吗？知道你还没下班，手机就先没电下班了吗？
2|comparison|251.27|256.95|原来你拿手机跟自己的生活比，后来变成了拿一台手机跟另外两台比。
2|comparison|256.95|260.49|对我够不够用，悄悄换成了比他们差不差。
2|names|264.54|270.80|你这么一想就明白了，哪怕把英文全换成大杯超大杯。
2|names|270.80|275.64|只要还是这么摆在一起比较，同样的纠结照样可能发生。
2|caveat|275.64|281.12|当然，这不等于每个品牌都在设局，更不等于买顶配就是交智商税。
2|needs|281.12|286.82|需要大屏、长续航，或者真要更好的镜头，升级完全有理由。
2|reason|292.09|295.91|我这次换手机，到底是受够了它的哪一点？
2|battery|300.98|305.66|下午四点就得满世界找插座，那就重点看实际续航。
2|storage|306.17|311.83|拍张照片还得先删半天东西，那就看容量，也看看自己的储存习惯。
2|solution|311.83|317.03|问题找到了，再回去看，多出来的这笔钱能不能把这件烦心事儿解决掉？
2|solution|324.02|330.47|解决不了，也不用光因为旁边摆了台更贵的。
2|solution|330.47|332.61|就觉得自己占了便宜。
2|final_price|339.84|343.52|再看刚才那台三千五百的手机，你要问的就清楚了。
2|final_fit|343.52|347.78|它是真的更适合我，还是被旁边那台衬得更划算？
2|closing|364.70|370.40|产品分几档是厂商的事，你需要哪一档，得让自己的生活说了算。
2|question|370.40|374.38|你上一次再加点买来的升级，后来真的用上了吗？
2|question|375.79|381.01|你上一次再加点买来的升级，后来真用上了吗？
2|question|397.27|401.61|你上次再加点买来的升级，后来真用上了吗？
'''
validation_groups = {'cup', 'reposition', 'caveat'}
loaded = {}
source_reports = []
for take in (1, 2):
    p = root/f'data/new_recordings/recording_{take:02d}.wav'
    y, sr = sf.read(p, always_2d=True, dtype='float32')
    rms = np.sqrt(np.mean(y*y, axis=0))
    # Select the strongest recorded channel; avoid cancellation if stereo is inverted.
    channel = int(np.argmax(rms))
    loaded[take] = (y[:, channel], sr)
    source_reports.append({'take': take, 'sample_rate': sr, 'seconds': len(y)/sr,
        'channels': y.shape[1], 'selected_channel': channel,
        'channel_rms': rms.tolist(), 'peak': float(np.abs(y).max()),
        'clipped_sample_fraction': float((np.abs(y)>=0.999).mean())})
records = []
for line in selections.strip().splitlines():
    take, group, start, end, label = line.split('|')
    take, start, end = int(take), float(start), float(end)
    y, sr = loaded[take]
    clip = y[round(start*sr):round(end*sr)]
    clip = resample_poly(clip, 1, 2)
    uid = f'rawvoice_{len(records):03d}'
    path = out/'clips'/f'{uid}.wav'
    sf.write(path, clip, 24000, subtype='PCM_16')
    records.append({'id': uid, 'audio': str(path), 'text': label, 'speaker': 'user_voice',
        'language': 'zh', 'duration': len(clip)/24000, 'take': take, 'content_group': group,
        'split': 'val' if group in validation_groups else 'train',
        'source_start': start, 'source_end': end,
        'label_review': 'local ASR + cross-take text review; no listening review',
        'peak': float(np.abs(clip).max()), 'rms': float(np.sqrt(np.mean(clip*clip)))})
assert all(1.5 <= r['duration'] <= 8 and r['rms'] > 0.001 for r in records)
assert not ({r['content_group'] for r in records if r['split']=='train'} &
            {r['content_group'] for r in records if r['split']=='val'})
(out/'manifest.jsonl').write_text(''.join(json.dumps(r, ensure_ascii=False)+'\n' for r in records), encoding='utf-8')
(out/'labels.tsv').write_text('id\ttake\tstart\tend\tsplit\ttext\n'+''.join(
    f"{r['id']}\t{r['take']}\t{r['source_start']}\t{r['source_end']}\t{r['split']}\t{r['text']}\n" for r in records), encoding='utf-8-sig')
summary = {'sources': source_reports, 'selected_clips': len(records),
    'selected_seconds': round(sum(r['duration'] for r in records), 2),
    'splits': {s: {'clips': sum(r['split']==s for r in records),
        'seconds': round(sum(r['duration'] for r in records if r['split']==s), 2)} for s in ('train','val')},
    'processing': 'one recorded channel, 48 kHz to 24 kHz, no denoising or music separation',
    'review_limit': 'Timing and labels are ASR-derived; human listening remains pending.'}
(out/'dataset_report.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
# A complete clean utterance from the user's newly provided raw recording.
reference_audio, reference_sr = loaded[2]
reference_audio = resample_poly(reference_audio[round(70.76*reference_sr):round(77.68*reference_sr)],1,2)
sf.write(out/'reference.wav', reference_audio, 24000, subtype='PCM_16')
print(json.dumps(summary, ensure_ascii=False, indent=2))
