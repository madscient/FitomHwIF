"""Y8950 の ADPCM を鳴らす試験用のパッチ patches/y8950adpcm.json と、ADPCM の RAM に書く像を作る。

    py mkadpcm.py               # パッチを作り直す（リポジトリの中）
    py mkadpcm.py --image DIR   # DIR に像 y8950adpcm.bin とカタログ y8950adpcm_catalog.json を書く（リポジトリの外に置く）

像は 1 周期 PERIOD サンプルの正弦波を ADPCM-B（YM2608・Y8950 の Delta-T）に符号化したもの。同じ像を Delta-N を変えて
鳴らし、音程を作る。像はこのスクリプトが毎回同じものを作るので、リポジトリに置かない（core.autocrlf が改行に見える
バイトを書き換えるのを避ける）。パッチの注記に像の sha256 の頭 16 桁を書き、--image はそれと比べて違えば止まる。

レジスタの書き方は FITOM_X の core/src/ADPCM_new.cpp の CYmDelta（Y8950 の kY8950_DeltaT）に倣う：
  - 開始・終了の番地はバイトの番地を 2 bit 右にずらした値（4 バイト単位）。08h は 00h（RAM、256Kbit の DRAM）
  - 音量は 12h に (音量 << 1)。音程は 10h・11h の Delta-N
  - キーオン：07h を止める並び（07h &= 7Fh、00h、01h、00h）、08h に定位（Y8950 は 00h）、04h に 1Bh と 80h、07h に A0h
  - キーオフ：07h を止める並び
プラグインは HWPlugin_Init で、カタログの ADPCM-B の像を番地 0 から書く（include/AdpcmLoader.hpp の loadAdpcmDelta）。
"""
import argparse, hashlib, json, math, sys
from pathlib import Path
from targets import LEAD_MS

sys.stdout.reconfigure(encoding='utf-8')
HERE = Path(__file__).resolve().parent
CLOCK = 3579545
FS_FULL = CLOCK / 72          # Delta-N = 65536 のときの再生の速さ [Hz]
PERIOD = 32                   # 正弦波の 1 周期のサンプル数
SAMPLES = 16384               # 像のサンプル数（8192 バイト）。いちばん高い音で 0.98 秒続き、note_ms より長い
AMPLITUDE = 0.35              # 正弦波の振幅（16bit のフルスケールに対する比）
NOTE_MS, REST_MS = 800, 200
# (注記の名前, 音の周波数 [Hz], 12h の値)。A4 だけ音量を約 6dB 下げる（12h は線形の倍率）
TONES = [
    ('C4', 261.63, 0xFE),
    ('E4', 329.63, 0xFE),
    ('G4', 392.00, 0xFE),
    ('A4', 440.00, 0x7F),
    ('C5', 523.25, 0xFE),
]
STEP_SCALE = [57, 57, 57, 57, 77, 102, 128, 153]


def encode(pcm):
    """ADPCM-B の符号化。1 バイトに 2 サンプル、先のサンプルが上位 4 bit"""
    x, step, nibbles = 0, 127, []
    for s in pcm:
        d = s - x
        q = min(abs(d) * 4 // step, 7)
        delta = (2 * q + 1) * step // 8
        if d < 0:
            x -= delta
            q |= 8
        else:
            x += delta
        x = max(-32768, min(32767, x))
        step = max(127, min(24576, STEP_SCALE[q & 7] * step // 64))
        nibbles.append(q)
    if len(nibbles) % 2:
        nibbles.append(0)
    return bytes((nibbles[i] << 4) | nibbles[i + 1] for i in range(0, len(nibbles), 2))


def decode(data):
    """encode の逆（像の確かめに使う）"""
    x, step, out = 0, 127, []
    for b in data:
        for q in (b >> 4, b & 15):
            delta = (2 * (q & 7) + 1) * step // 8
            x = x - delta if q & 8 else x + delta
            x = max(-32768, min(32767, x))
            step = max(127, min(24576, STEP_SCALE[q & 7] * step // 64))
            out.append(x)
    return out


def image():
    table = [round(AMPLITUDE * 32767 * math.sin(2 * math.pi * k / PERIOD)) for k in range(PERIOD)]
    return encode([table[i % PERIOD] for i in range(SAMPLES)]), table


def w(reg, val):
    return {'reg': f'0x{reg:02X}', 'val': f'0x{val:02X}'}


STOP = [w(0x07, 0x20), w(0x07, 0x00), w(0x07, 0x01), w(0x07, 0x00)]


def patch(img):
    end = (len(img) - 1) >> 2
    channels = [{'ch': 99, '_comment': 'lead (silence)', 'init': [], 'key_on': [], 'key_off': [],
                 'note_ms': LEAD_MS, 'rest_ms': 0}]
    for ch, (name, hz, vol) in enumerate(TONES):
        dn = round(hz * PERIOD / FS_FULL * 65536)
        actual = dn * FS_FULL / 65536 / PERIOD
        channels.append({
            'ch': ch,
            '_comment': f'ADPCM {actual:.2f}Hz {name} deltaN=0x{dn:04X} vol=0x{vol:02X}',
            'init': [],
            'key_on': [w(0x09, 0x00), w(0x0A, 0x00), w(0x0B, end & 0xFF), w(0x0C, end >> 8),
                       w(0x10, dn & 0xFF), w(0x11, dn >> 8), w(0x12, vol)]
                      + STOP + [w(0x08, 0x00), w(0x04, 0x1B), w(0x04, 0x80), w(0x07, 0xA0)],
            'key_off': STOP,
        })
    sha = hashlib.sha256(img).hexdigest()[:16]
    return {
        '_comment': [
            'FitomHwIF の実機の試験用。mkadpcm.py で作った。Y8950 の ADPCM を、ADPCM の RAM に書いた正弦波の像で鳴らす。',
            f'像は mkadpcm.py --image で作る（{len(img)} バイト、sha256 {sha}）。カタログのキー ADPCM-B。',
            'レジスタの値と書き込みの並びは FITOM_X の core/src/ADPCM_new.cpp の CYmDelta。',
            f'音程の注記は Delta-N から計算した周波数（{CLOCK} / 72 × Delta-N / 65536 / {PERIOD}）。',
        ],
        'sample_rate': 48000,
        'global': {'note_ms': NOTE_MS, 'rest_ms': REST_MS},
        'chips': {'Y8950': {
            '_comment': 'Y8950 ADPCM。FM 部は鳴らさない',
            'clock': CLOCK,
            'init': [w(0x01, 0x00)] + STOP,
            'channels': channels,
        }},
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--image', help='像とカタログを書くディレクトリ（リポジトリの外）')
    a = ap.parse_args()
    img, table = image()
    dec = decode(img)
    tail = dec[PERIOD * 64:]
    err = math.sqrt(sum((d - table[(i + PERIOD * 64) % PERIOD]) ** 2 for i, d in enumerate(tail)) / len(tail))
    sig = AMPLITUDE * 32767 / math.sqrt(2)
    print(f'像 {len(img)} バイト、復号した波形の誤差 {20 * math.log10(err / sig):.1f}dB（正弦波の RMS に対する比。頭 64 周期を除く）')
    if a.image:
        out = Path(a.image)
        if out.resolve().is_relative_to(HERE.parents[1]):
            sys.exit('像はリポジトリの外に置く')
        pj = json.loads((HERE / 'patches' / 'y8950adpcm.json').read_text(encoding='utf-8'))
        want = patch(img)['_comment'][1]
        if pj['_comment'][1] != want:
            sys.exit('patches/y8950adpcm.json の像の記述が、今作った像と違う。mkadpcm.py でパッチを作り直す')
        out.mkdir(parents=True, exist_ok=True)
        (out / 'y8950adpcm.bin').write_bytes(img)
        (out / 'y8950adpcm_catalog.json').write_text(
            json.dumps({'images': {'ADPCM-B': 'y8950adpcm.bin'}}, indent=2) + '\n', encoding='utf-8', newline='\n')
        print(f'書いた：{out / "y8950adpcm.bin"}、{out / "y8950adpcm_catalog.json"}')
        return
    path = HERE / 'patches' / 'y8950adpcm.json'
    p = patch(img)
    path.write_text(json.dumps(p, indent=2, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    for c in p['chips']['Y8950']['channels'][1:]:
        print(c['_comment'])


if __name__ == '__main__':
    main()
