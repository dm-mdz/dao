"""continuity_audit.py 与 blind_review_kit.py 单元测试套件（qi-qa v6 / shi-team-qc v4）。"""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import cv2
import numpy as np

QA_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(QA_DIR))

import blind_review_kit  # noqa: E402
import continuity_audit  # noqa: E402


def _make_synthetic_video(out_mp4: Path, fps: int = 15) -> Path:
    """合成 12 秒测试视频（320x180 @ 15fps，含 3 个硬切）：
      - 0..3s  (mm01): 深蓝夜雨背景 + 左侧棕色矩形（稳定）
      - 3..6s  (mm02): 同场几乎连续（深蓝夜雨背景 + 略右移棕色矩形，正常切点）
      - 6..9s  (mm03): 同场严重突变（亮白日光背景 + 红色大圆形 + 强对比条纹，Sev-0 突变切点）
      - 9..12s (scale): 信息图卡片（黄底黑框，跨类转场，不应被误报为同场穿帮）
    """
    w, h = 320, 180
    tmp_avi = out_mp4.with_suffix('.avi')
    writer = cv2.VideoWriter(str(tmp_avi), cv2.VideoWriter_fourcc(*'MJPG'), fps, (w, h))
    assert writer.isOpened()

    for fi in range(12 * fps):
        t = fi / fps
        frame = np.zeros((h, w, 3), dtype=np.uint8)
        if t < 3.0:
            # 深蓝夜雨背景 + 左侧棕色主体
            frame[:, :] = (65, 32, 18)
            cv2.rectangle(frame, (55, 55), (155, 135), (45, 78, 125), -1)
            cv2.circle(frame, (105, 80), 16, (90, 140, 180), -1)
        elif t < 6.0:
            # 正常连续切点：同色调、略微推进偏移
            frame[:, :] = (68, 35, 20)
            cv2.rectangle(frame, (68, 52), (172, 138), (48, 82, 128), -1)
            cv2.circle(frame, (120, 78), 18, (92, 144, 184), -1)
        elif t < 9.0:
            # 严重突变切点：色调、亮度、结构完全断裂
            frame[:, :] = (235, 240, 245)
            cv2.circle(frame, (220, 90), 52, (35, 35, 230), -1)
            for x in range(10, 160, 18):
                cv2.line(frame, (x, 20), (x + 12, 150), (30, 190, 40), 4)
        else:
            # 跨类信息图卡片
            frame[:, :] = (160, 220, 235)
            cv2.rectangle(frame, (30, 30), (290, 150), (30, 30, 40), 4)
            cv2.line(frame, (160, 30), (160, 150), (30, 30, 40), 3)
        writer.write(frame)
    writer.release()

    subprocess.run(
        [
            'ffmpeg', '-y', '-v', 'error', '-i', str(tmp_avi),
            '-f', 'lavfi', '-t', '12', '-i', 'sine=frequency=440:sample_rate=48000',
            '-c:v', 'libx264', '-crf', '18', '-pix_fmt', 'yuv420p',
            '-c:a', 'aac', '-b:a', '128k', '-shortest',
            str(out_mp4),
        ],
        check=True,
    )
    tmp_avi.unlink(missing_ok=True)
    return out_mp4


class TestContinuityAuditAndBlindKit(unittest.TestCase):
    def test_continuity_audit_no_clip_end_to_end(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vid = _make_synthetic_video(root / 'synth_008.mp4')
            edl = root / 'edl.json'
            edl.write_text(
                json.dumps({
                    'segs': [
                        {'kind': 'gfx', 'gfx': 'mm01', 't0': 10.0, 't1': 13.0},
                        {'kind': 'gfx', 'gfx': 'mm02', 't0': 13.0, 't1': 16.0},
                        {'kind': 'gfx', 'gfx': 'mm03', 't0': 16.0, 't1': 19.0},
                        {'kind': 'gfx', 'gfx': 'scale', 't0': 19.0, 't1': 22.0},
                    ]
                }),
                encoding='utf-8',
            )
            out_dir = root / 'audit_out'
            rc = continuity_audit.main([
                '--video', str(vid),
                '--edl', str(edl),
                '--edl-offset', '10.0',
                '--out', str(out_dir),
                '--no-clip',
                '--fail-on-sev0',
            ])
            self.assertEqual(rc, 1, '存在同场严重突变切点时 --fail-on-sev0 应返回退出码 1')

            rep_path = out_dir / 'continuity_audit.json'
            diff_jpg = out_dir / 'pairwise_diff.jpg'
            reel_mp4 = out_dir / 'exception_reel.mp4'
            self.assertTrue(rep_path.exists())
            self.assertTrue(diff_jpg.exists() and diff_jpg.stat().st_size > 1000)
            self.assertTrue(reel_mp4.exists() and reel_mp4.stat().st_size > 2000)

            rep = json.loads(rep_path.read_text(encoding='utf-8'))
            self.assertIn('thresholds', rep)
            self.assertEqual(len(rep['cuts']), 3)

            c_norm, c_break, c_cross = rep['cuts']
            self.assertTrue(c_norm['same_narrative_scene'])
            self.assertEqual(c_norm['risk_level'], 'normal')

            self.assertTrue(c_break['same_narrative_scene'])
            self.assertIn(c_break['risk_level'], ('sev0_candidate', 'high_risk'))
            self.assertGreater(len(c_break['reasons']), 0)

            self.assertFalse(c_cross['same_narrative_scene'])
            self.assertEqual(c_cross['risk_level'], 'cross_type_transition')

    def test_blind_prepare_deidentification_and_windows(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # 故意使用高度敏感项目/镜头文件名验证去溯源
            vid = _make_synthetic_video(root / 'sample_ep_008_mm01_v16_continuity.mp4')
            audit_json = root / 'audit.json'
            audit_json.write_text(
                json.dumps({
                    'video': str(vid),
                    'cuts': [
                        {
                            'cut_id': 'C02',
                            't_sec': 6.0,
                            'shot_before': '#01 mm02',
                            'shot_after': '#02 mm03',
                            'risk_level': 'sev0_candidate',
                            'reasons': ['clip_body<0.78'],
                        }
                    ],
                }),
                encoding='utf-8',
            )
            pkt = root / 'blind_pkt'
            rc = blind_review_kit.main([
                'prepare',
                '--video', str(vid),
                '--audit', str(audit_json),
                '--out', str(pkt),
                '--window-sec', '7',
                '--overlap-sec', '3',
                '--cut-fps', '5',
            ])
            self.assertEqual(rc, 0)

            # 验证中性命名文件齐全
            expected = {'win_01.mp4', 'win_02.mp4', 'cut_01_clip.mp4', 'cut_01_5fps_sheet.jpg', 'blind_prompt.md', 'ledger_schema.json', 'manifest.json'}
            actual = {p.name for p in pkt.iterdir()}
            self.assertTrue(expected.issubset(actual), f'缺少预期产物: {expected - actual}')

            # 验证重叠窗口时间戳正确（12s 视频，7s 窗 3s 重叠 -> [0,7], [4,11], [5,12]）
            manifest = json.loads((pkt / 'manifest.json').read_text(encoding='utf-8'))
            self.assertTrue(manifest['INTERNAL_DIRECTOR_ONLY'])
            self.assertGreaterEqual(len(manifest['windows']), 2)
            w0, w1 = manifest['windows'][0], manifest['windows'][1]
            self.assertGreaterEqual(w0['orig_t1'] - w1['orig_t0'], 2.5)

            # 绝对去溯源检查：面向盲审员的全部文件名与文本不含任何敏感词
            forbidden_terms = ['sample_ep', 'mm01', 'mm02', 'mm03', 'v16', '穿帮测试', 'synth_008']
            for p in pkt.iterdir():
                if p.name == 'manifest.json':
                    continue
                for term in forbidden_terms:
                    self.assertNotIn(term, p.name, f'文件名泄露溯源词 {term}: {p.name}')
            prompt_txt = (pkt / 'blind_prompt.md').read_text(encoding='utf-8')
            schema_txt = (pkt / 'ledger_schema.json').read_text(encoding='utf-8')
            for term in forbidden_terms:
                self.assertNotIn(term, prompt_txt)
                self.assertNotIn(term, schema_txt)

            # 验证导出 mp4 元数据已剥离
            meta = subprocess.check_output(
                ['ffprobe', '-v', 'error', '-show_format', '-of', 'json', str(pkt / 'win_01.mp4')],
                text=True,
            )
            for term in forbidden_terms:
                self.assertNotIn(term, meta)

    def test_blind_diff_detects_all_five_sev0_categories(self):
        ledger = {
            'packet_id': 'pkt_regression',
            'blind_retelling': [{'source_file': 'win_01.mp4', 'observed_facts': 'observed multiple breaks'}],
            'shots': [
                # Shot 1 -> 2: 黑马封闭篷车变白马伞车
                {
                    'shot_seq': 1, 't_start': 0.0, 't_end': 3.0, 'scene_group': 'scene_rain_gate',
                    'characters': [{'role_label': 'prince', 'face_traits': 'young man serious', 'costume': 'dark robe', 'art_style': 'painterly realistic', 'position': 'inside_carriage'}],
                    'vehicles_animals': [
                        {'type': 'horse', 'color': 'black', 'roof_or_structure': 'none', 'count': 1},
                        {'type': 'carriage', 'color': 'dark_wood', 'roof_or_structure': 'enclosed_carriage', 'count': 1},
                    ],
                    'supporting_cast_count': 2, 'exit_shown': False,
                    'architecture': {'door_type': 'red_double_door', 'wall_material': 'grey_stone_wall', 'lighting_mood': 'rainy_night'},
                    'action_event': 'carriage approaching gate', 'action_contact_target': 'ground', 'physics_anomaly': 'none',
                },
                {
                    'shot_seq': 2, 't_start': 3.0, 't_end': 6.0, 'scene_group': 'scene_rain_gate',
                    'characters': [{'role_label': 'prince', 'face_traits': 'older bearded face', 'costume': 'bright yellow robe', 'art_style': 'flat 2d cartoon', 'position': 'inside_carriage'}],
                    'vehicles_animals': [
                        {'type': 'horse', 'color': 'white', 'roof_or_structure': 'none', 'count': 1},
                        {'type': 'carriage', 'color': 'light_wood', 'roof_or_structure': 'open_umbrella_cart', 'count': 1},
                    ],
                    'supporting_cast_count': 2, 'exit_shown': False,
                    'architecture': {'door_type': 'red_double_door', 'wall_material': 'grey_stone_wall', 'lighting_mood': 'rainy_night'},
                    'action_event': 'swinging wooden staff at horse', 'action_contact_target': 'thin_air', 'physics_anomaly': 'none',
                },
                # Shot 2 -> 3: 马匹消失 + 侍从凭空消失 + 门墙结构突变 + 人物从远处瞬移至门前
                {
                    'shot_seq': 3, 't_start': 6.0, 't_end': 9.0, 'scene_group': 'scene_rain_gate',
                    'characters': [
                        {'role_label': 'king', 'face_traits': 'bearded ruler', 'costume': 'imperial robe', 'art_style': 'painterly realistic', 'position': 'far_courtyard_background'},
                    ],
                    'vehicles_animals': [
                        {'type': 'horse', 'color': 'white', 'roof_or_structure': 'none', 'count': 0},
                        {'type': 'carriage', 'color': 'light_wood', 'roof_or_structure': 'open_umbrella_cart', 'count': 1},
                    ],
                    'supporting_cast_count': 0, 'exit_shown': False,
                    'architecture': {'door_type': 'single_plain_wood_door', 'wall_material': 'white_plaster_brick', 'lighting_mood': 'rainy_night'},
                    'action_event': 'standing', 'action_contact_target': 'none', 'physics_anomaly': 'none',
                },
                {
                    'shot_seq': 4, 't_start': 9.0, 't_end': 12.0, 'scene_group': 'scene_rain_gate',
                    'characters': [
                        {'role_label': 'king', 'face_traits': 'bearded ruler', 'costume': 'imperial robe', 'art_style': 'painterly realistic', 'position': 'at_door_foreground'},
                    ],
                    'vehicles_animals': [
                        {'type': 'carriage', 'color': 'light_wood', 'roof_or_structure': 'open_umbrella_cart', 'count': 1},
                    ],
                    'supporting_cast_count': 0, 'exit_shown': False,
                    'architecture': {'door_type': 'single_plain_wood_door', 'wall_material': 'white_plaster_brick', 'lighting_mood': 'rainy_night'},
                    'action_event': 'none', 'action_contact_target': 'none', 'physics_anomaly': 'none',
                },
            ],
        }
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            lp = root / 'ledger.json'
            op = root / 'diff.json'
            lp.write_text(json.dumps(ledger, ensure_ascii=False), encoding='utf-8')
            rc = blind_review_kit.main(['diff', '--ledger', str(lp), '--out', str(op), '--fail-on-sev0'])
            self.assertEqual(rc, 1)
            res = json.loads(op.read_text(encoding='utf-8'))
            self.assertFalse(res['gate_b_pass'])
            rule_ids = {v['rule_id'] for v in res['violations']}
            # 验证 5 类 Sev-0 违规全部确定性检出
            self.assertIn('character_face_change', rule_ids)
            self.assertIn('character_style_change', rule_ids)
            self.assertIn('vehicle_animal_color_change', rule_ids)
            self.assertIn('vehicle_animal_structure_change', rule_ids)
            self.assertIn('vehicle_animal_vanished', rule_ids)
            self.assertIn('supporting_cast_vanished', rule_ids)
            self.assertIn('character_position_teleport', rule_ids)
            self.assertIn('architecture_door_change', rule_ids)
            self.assertIn('architecture_wall_change', rule_ids)
            self.assertIn('action_contact_miss', rule_ids)
            for v in res['violations']:
                self.assertEqual(v['severity'], 'Sev-0')

    def test_blind_diff_clean_ledger_zero_false_positives_and_policy_guard(self):
        clean_ledger = {
            'packet_id': 'pkt_clean',
            'blind_retelling': [{'source_file': 'win_01.mp4', 'observed_facts': 'consistent sequence'}],
            'shots': [
                {
                    'shot_seq': 1, 't_start': 0.0, 't_end': 3.0, 'scene_group': 'scene_A',
                    'characters': [{'role_label': 'officer', 'face_traits': 'middle aged bearded man', 'costume': 'black official robe', 'art_style': 'painterly ink realistic', 'position': 'center_left'}],
                    'vehicles_animals': [{'type': 'horse', 'color': 'black', 'roof_or_structure': 'none', 'count': 1}],
                    'supporting_cast_count': 2, 'exit_shown': False,
                    'architecture': {'door_type': 'red_double_door', 'wall_material': 'grey_stone_wall', 'lighting_mood': 'rainy_night'},
                    'action_event': 'striking horse flank with rod', 'action_contact_target': 'horse_flank', 'physics_anomaly': 'none',
                },
                {
                    'shot_seq': 2, 't_start': 3.0, 't_end': 6.0, 'scene_group': 'scene_A',
                    'characters': [{'role_label': 'Officer', 'face_traits': 'middle aged bearded man', 'costume': 'black official robe', 'art_style': 'painterly ink realistic', 'position': 'center_left'}],
                    'vehicles_animals': [{'type': 'horse', 'color': 'black', 'roof_or_structure': 'none', 'count': 1}],
                    'supporting_cast_count': 0, 'exit_shown': True,  # 交代了离场，不误报
                    'architecture': {'door_type': 'red_double_door', 'wall_material': 'grey_stone_wall', 'lighting_mood': 'rainy_night'},
                    'action_event': 'standing', 'action_contact_target': 'none', 'physics_anomaly': 'none',
                },
            ],
        }
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            lp = root / 'clean.json'
            op = root / 'clean_diff.json'
            lp.write_text(json.dumps(clean_ledger, ensure_ascii=False), encoding='utf-8')
            rc = blind_review_kit.main(['diff', '--ledger', str(lp), '--out', str(op), '--fail-on-sev0'])
            self.assertEqual(rc, 0)
            res = json.loads(op.read_text(encoding='utf-8'))
            self.assertTrue(res['gate_b_pass'])
            self.assertEqual(res['sev0_count'], 0)

            # 注入非法豁免字段，必须被 policy_violation 阻断
            bad_ledger = json.loads(json.dumps(clean_ledger))
            bad_ledger['shots'][0]['waived_as_existing_asset'] = True
            bad_ledger['notes'] = 'downgraded_to_L2 because old asset'
            lp_bad = root / 'bad.json'
            op_bad = root / 'bad_diff.json'
            lp_bad.write_text(json.dumps(bad_ledger, ensure_ascii=False), encoding='utf-8')
            rc_bad = blind_review_kit.main(['diff', '--ledger', str(lp_bad), '--out', str(op_bad), '--fail-on-sev0'])
            self.assertEqual(rc_bad, 1)
            res_bad = json.loads(op_bad.read_text(encoding='utf-8'))
            self.assertFalse(res_bad['gate_b_pass'])
            self.assertGreaterEqual(res_bad['policy_violation_count'], 2)


if __name__ == '__main__':
    unittest.main()
