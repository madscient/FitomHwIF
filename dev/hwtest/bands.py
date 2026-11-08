"""録音と対照（エミュレータ）の、1/3 オクターブ帯域ごとの大きさを比べる。compare.py が見ない高域（基音と倍音 h2〜h5 より上）を見る。

    py bands.py --control CONTROL.wav [--chip OPLL] TAKE.wav [TAKE.wav ...]

区間ごとに、中ほどのスペクトルを帯域に分けて大きさ（dBFS、RMS）を出す。録音は利得を引いて（listen.py と同じ。音程のある
区間の基音の大きさの差の中央値）対照と比べる。録音の雑音の床から SNR_MIN_DB 上がらない帯域は使わない。対照は WAV を
直接読むので、control/ の CSV は要らない。対照は 1 つの WAV（listen.py が control_wav/ に描く）。

表は帯域ごとに、使えた区間の数、差（実測 − 対照）の中央値と範囲、回ごとの幅（複数回のとき）、対照と実測の大きさの中央値。
|中央値| が NOTE_DB 以上なら `!`。NOTE_DB は目安で、測って決めた値ではない。これは判定ではなく（印は compare.py の役目）、
どの帯域に差があるかを見る表。実機のアナログ段の帯域（MSE の FM の経路は 10kHz で約 -2.4dB、15kHz で約 -4.3dB と
回路図から計算した値）は引いていない。
"""
import argparse, statistics, sys
from pathlib import Path
import numpy as np
from targets import TARGETS
from listen import gain_db
import notes

HERE = Path(__file__).resolve().parent
BANDS = [250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000]
SNR_MIN_DB = 10.0
NOTE_DB = 6.0
CONTROL_FLOOR_DB = -120.0  # 対照はデジタルの無音まで下がる。比べるときの下限


def segment_bands(xh, rate, rows, sched, noise):
    """区間ごとに [(帯域の大きさ dBFS, 帯域の雑音の床 dBFS), ...]。鳴らない区間は None"""
    m = xh.sum(axis=1) / 2
    ms = rate / 1000
    out = []
    for s, r in zip(sched, rows):
        if s['label'].startswith('lead') or r.get('silent'):
            out.append(None)
            continue
        on = int(r['t_on_ms'] * ms)
        off = on + int(s['note'] * ms)
        a, b = on + int(100 * ms), off - int(50 * ms)
        if b - a < int(100 * ms):
            a, b = on, off
        seg = m[a:b]
        n = len(seg)
        mag, df = notes.spectrum(seg, rate)
        nfft = 2 * (len(mag) - 1)
        sw = float(np.sum(np.hanning(n) ** 2))
        ns = noise.spec(n) if noise is not None else None
        res = []
        for fc in BANDS:
            lo = max(int(fc / 2 ** (1 / 6) / df), 1)
            hi = min(int(fc * 2 ** (1 / 6) / df) + 1, len(mag))
            p = 2 * float(np.sum(mag[lo:hi] ** 2)) / (nfft * sw)
            pn = 2 * float(np.sum(ns[lo:hi] ** 2)) / (nfft * sw) if ns is not None else 0.0
            res.append((notes.pdb(p), notes.pdb(pn)))
        out.append(res)
    return out


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('takes', nargs='+')
    ap.add_argument('--control', required=True)
    ap.add_argument('--chip', default='OPLL')
    a = ap.parse_args()
    sched = notes.schedule(HERE / 'patches' / f'{TARGETS[a.chip][0]}.json')

    ctl, rate = notes.read_wav(a.control)
    ref = notes.load_ref(a.control)
    ctl_rows, _ = notes.measure(ctl, rate, sched, False, ref)
    ctl_b = segment_bands(notes.highpass(ctl, rate), rate, ctl_rows, sched, None)

    per_take = []  # 回ごとに、帯域ごとの (差のリスト, 実測のリスト, 対照のリスト)
    for path in a.takes:
        x, r2 = notes.read_wav(path)
        if r2 != rate:
            sys.exit(f'標本化周波数が違う：対照 {rate}、{path} {r2}')
        rows, shift = notes.measure(x, rate, sched, False, ref)
        g, ng = gain_db(rows, ctl_rows)
        xh = notes.highpass(x, rate)
        ms = rate / 1000
        first = next(r for s, r in zip(sched, rows) if not s['label'].startswith('lead'))
        nb = int(first['t_on_ms'] * ms) - int(20 * ms)
        noise = notes.Noise(xh, rate, max(nb - int(notes.NOISE_MAX_MS * ms), 0), nb)
        tb = segment_bands(xh, rate, rows, sched, noise)
        cols = [([], [], []) for _ in BANDS]
        for rb, cb in zip(tb, ctl_b):
            if rb is None or cb is None:
                continue
            for k, ((lv, nz), (cl, _)) in enumerate(zip(rb, cb)):
                if lv - nz < SNR_MIN_DB:
                    continue
                cl = max(cl, CONTROL_FLOOR_DB)
                cols[k][0].append(lv - g - cl)
                cols[k][1].append(lv - g)
                cols[k][2].append(cl)
        per_take.append(cols)
        print(f'# {Path(path).name}: 全体の位置 {shift:+.0f}ms、利得 {g:+.1f}dB（{ng} 区間）')

    print(f'帯域 [Hz]  使えた区間   差の中央値 [dB]（範囲）        回ごとの幅   対照 [dBFS]  実測 [dBFS]   （! は |中央値| ≥ {NOTE_DB:.0f}dB）')
    for k, fc in enumerate(BANDS):
        meds = [statistics.median(t[k][0]) for t in per_take if t[k][0]]
        if not meds:
            print(f'{fc:8d}   0             判定できない（雑音の床から {SNR_MIN_DB:.0f}dB 上がる区間が無い）')
            continue
        alld = [d for t in per_take for d in t[k][0]]
        med = statistics.median(meds)
        spread = max(meds) - min(meds)
        cl = statistics.median([v for t in per_take for v in t[k][2]])
        rl = statistics.median([v for t in per_take for v in t[k][1]])
        used = statistics.median([len(t[k][0]) for t in per_take])
        flag = '!' if abs(med) >= NOTE_DB else ' '
        print(f'{fc:8d}   {used:4.0f}        {med:+7.1f} ({min(alld):+6.1f} .. {max(alld):+6.1f})   {spread:5.1f}       {cl:7.1f}     {rl:7.1f}    {flag}')


if __name__ == '__main__':
    main()
