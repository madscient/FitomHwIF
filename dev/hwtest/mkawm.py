"""OPL4 の AWM（波形メモリの部）を鳴らす試験用のパッチ patches/opl4awm.json を作る。

    py mkawm.py FITOM_X_DIR

FMEngineTest に AWM のパッチが無いので、このリポジトリで作る。音色は内蔵の波形 ROM（YRW801）のもので、
波形番号と音程・音量の校正値は FITOM_X の config/profiles/opl4awm_yrw801_gm.samplezonebank.json から取る
（ALSA の sound/drivers/opl4/yrw801.c の写し）。音程と音量のレジスタの値は、FITOM_X の core/src/OPL4.cpp
（COPL4AWM の getFnumber・updateVolExp・updatePanpot・updateKey）と同じ式で作る。

書き込みの並びも FITOM_X に倣い、波形番号（08h〜）の直後に、待たずに音量・定位・音程・キーオンを書く。
実チップは波形番号を書くと音色のヘッダを読む（約 300us。openMSX の YMF278B.cc の注記にあるデータシートの値）。
その間の書き込みの扱いを、実機で確かめるため。

初期化で FM 部の 105h に 03h（NEW・NEW2）を書く。NEW2 が 0 の間、AWM への書き込みは捨てられる（ymfm）。
AWM の F8h・F9h（FM と AWM の混ぜる量）は、FITOM_X の COPL4AWM::init と同じく 0（最大）にする。
"""
import json, subprocess, sys
from pathlib import Path
from targets import LEAD_MS

sys.stdout.reconfigure(encoding='utf-8')
ZONES = 'config/profiles/opl4awm_yrw801_gm.samplezonebank.json'
CLOCK = 33868800
# (GM のプログラム番号 0 始まり, MIDI のノート番号, 定位 -7〜+7)。持続する音色を選び、音程は 262〜440Hz に置く。
# 定位は -7 で左だけ、+7 で右だけ（4 bit の 2 の補数。FITOM_X の updatePanpot と同じ向き）
TONES = [
    (16, 60, -7),   # Drawbar Organ
    (73, 62, 7),    # Flute
    (74, 64, 0),    # Recorder
    (71, 65, -7),   # Clarinet
    (80, 67, 7),    # Lead 1 (square)
    (52, 69, 0),    # Choir Aahs
]
VOLUME_BOOST = 8   # FITOM_X の COPL4AWM::kVolumeBoost


def fnum_octave(note, zone):
    """FITOM_X の COPL4AWM::getFnumber（fineFreq・LFO なし）"""
    pitch = (note - 60) * 128 * zone['key_scaling'] / 100 + 60 * 128 + zone['pitch_offset']
    ipitch = round(min(max(pitch, 0), 0x5FFF))
    octave = ipitch // 0x600 - 8
    within = ipitch % 0x600
    fnum = min(max(round(1024 * (2 ** (within / 1536) - 1)), 0), 1023)
    return fnum, octave


def total_level(zone):
    """FITOM_X の COPL4AWM::updateVolExp で、音量・エクスプレッション・ベロシティがどれも 127 のとき
    （calcVolExpVel が 127 を返し、補正の前の TL が 0）"""
    tl = zone['tone_attenuate']
    tl = 127 - (127 - tl) * zone['volume_factor'] // 254
    return min(max(tl - VOLUME_BOOST, 0), 0x7E)


def w(reg, val, port=2):
    return {'reg': f'0x{reg:02X}', 'val': f'0x{val:02X}', 'port': port}


def main():
    src = Path(sys.argv[1])
    rev = subprocess.run(['git', '-C', str(src), 'rev-parse', '--short', 'HEAD'],
                         capture_output=True, text=True, check=True).stdout.strip()
    dirty = subprocess.run(['git', '-C', str(src), 'status', '--porcelain', '--', ZONES],
                           capture_output=True, text=True, check=True).stdout.strip()
    if dirty:
        sys.exit(f'FITOM_X の {ZONES} に未コミットの変更がある。出所を書けないので止める')
    bank = json.loads((src / ZONES).read_text(encoding='utf-8'))
    progs = {p['prog']: p for p in bank['patches']}
    channels = [{'ch': 99, '_comment': 'lead (silence)', 'init': [], 'key_on': [], 'key_off': [],
                 'note_ms': LEAD_MS, 'rest_ms': 0}]
    for ch, (prog, note, pan) in enumerate(TONES):
        p = progs[prog]
        zone = next(z for z in p['zones'] if z['key_min'] <= note <= z['key_max'])
        wave = zone['wave_index']
        fnum, octave = fnum_octave(note, zone)
        tl = total_level(zone)
        pan4 = pan & 0x0F
        hz = 440 * 2 ** ((note - 69) / 12)
        side = {-7: 'L', 7: 'R', 0: 'LR'}[pan]
        channels.append({
            'ch': ch,
            '_comment': f'AWM CH{ch} {p["name"]} wave={wave} note={note} ({hz:.1f}Hz) pan={side} '
                        f'oct={octave} fnum=0x{fnum:03X} TL=0x{tl:02X}',
            'port': 2,
            'init': [],
            'key_on': [
                w(0x20 + ch, (wave >> 8) & 1),
                w(0x08 + ch, wave & 0xFF),
                w(0x50 + ch, (tl << 1) | 1),
                w(0x68 + ch, pan4),
                w(0x20 + ch, ((fnum & 0x7F) << 1) | ((wave >> 8) & 1)),
                w(0x38 + ch, ((octave & 0x0F) << 4) | ((fnum >> 7) & 0x07)),
                w(0x68 + ch, 0x80 | 0x20 | pan4),
            ],
            'key_off': [w(0x68 + ch, pan4)],
        })
    out = {
        '_comment': [
            'FitomHwIF の実機の試験用。mkawm.py で作った。OPL4 の AWM を、内蔵の波形 ROM（YRW801）の音色で鳴らす。',
            f'波形番号と校正値は FITOM_X {rev} の {ZONES}、レジスタの値の式と書き込みの並びは FITOM_X の core/src/OPL4.cpp。',
            '音程の注記は MIDI のノートの平均律の周波数（校正値が合っていれば鳴る音程）。',
        ],
        'sample_rate': 48000,
        'global': {'note_ms': 800, 'rest_ms': 200},
        'chips': {'OPL4': {
            '_comment': 'OPL4 (YMF278B) AWM 6ch。初期化で NEW2 を立て、F8h・F9h を 0（最大）にする',
            'clock': CLOCK,
            'init': [w(0x05, 0x03, 1), w(0xF8, 0x00), w(0xF9, 0x00)],
            'channels': channels,
        }},
    }
    path = Path(__file__).resolve().parent / 'patches' / 'opl4awm.json'
    path.write_text(json.dumps(out, indent=2, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    for c in channels[1:]:
        print(c['_comment'])


if __name__ == '__main__':
    main()
