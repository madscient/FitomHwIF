"""OPZ の周波数の試験（mkopz.py の patches/opzfreq.json）を、鳴らした WAV から測り、2 つの見込みと比べる。

    py opzfreq.py patches/opzfreq.json WAV [WAV ...] [--offline]

区間の位置の決め方は opzkey.py と同じ（MARK1・MARK2 から書き込み 1 件の時間を求め、区間の音程で追い直す）。
区間ごとに、発音の中ほど（頭 150ms と尻 50ms を除く）のスペクトルで 30Hz〜8kHz の最大のピークの周波数を
放物線で補間して測る。チップと録音機のクロックの比は、MARK1・MARK2（MUL 1・FINE 0・DT2 0、KC 4Ah）の測った
周波数と見込み（439.94Hz）の比の平均で取り、見込みに掛けてから比べる。

見込み（3.579545MHz のとき。値は mkopz.py の freq_predict()）：
  LLE   YM2414-LLE の読み。倍率のモードは 基の周波数 × DT2 の倍率 × (MUL + FINE / 16)（MUL = 0 は 0.5）。
        固定周波数のモードは クロック / 64 × 300 × 2^FXR × (FXF + FINE / 16) / 2^20 ≒ 2^FXR × (16 × FXF + FINE) Hz
        （FXF = 0 は 0.5）
  page  Undocumented Sound Chips の式。倍率は MUL × (DT2 の倍率 + FINE × FT の刻み)、固定周波数は
        2^FXR × FXF × 16 + FINE
測った周波数が見込みの ±TOL 以内なら合ったとする。両方の見込みが TOL × 2 より近い区間は、どちらとも決めない（both）。
"""
import argparse, json, sys
from pathlib import Path
import numpy as np
import notes
import sccmirror
import opzkey

TOL = 0.001          # 0.1%。区間の FFT は 0.4 秒で、補間した周波数の誤差は 0.01% 程度（描画で確かめた）
HEAD_MS, TAIL_MS = 150, 50
BASE_HZ = 439.94


def peak(x, rate, a, b):
    """[a, b) の 30Hz〜8kHz の最大のピークの (周波数, 近くの床からの dB)"""
    seg = x[a:b] * np.hanning(b - a)
    n = 1 << 21
    s = np.abs(np.fft.rfft(seg, n))
    df = rate / n
    lo, hi = int(30 / df), int(8000 / df)
    k = lo + int(np.argmax(s[lo:hi]))
    y0, y1, y2 = np.log(s[k - 1:k + 2] + 1e-12)
    d = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2)
    f = (k + d) * df
    near = np.concatenate([s[int(k * 0.7):int(k * 0.95)], s[int(k * 1.05):int(k * 1.3)]])
    return f, 20 * np.log10(s[k] / (np.median(near) + 1e-12))


def judge_wav(patch, wav, offline):
    expect = json.loads(Path(patch).read_text(encoding='utf-8'))['_opzfreq']
    sched = notes.schedule(patch)
    x, rate = notes.read_wav(wav)
    x = notes.highpass(x, rate)
    times, w, why = opzkey.locate(patch, sched, expect, x, rate, offline)
    if why:
        return None, why, None
    mono = x.mean(axis=1)
    ms = rate / 1000
    meas = {}
    for e in expect:
        s = next(s for s in sched if s['label'] == e['label'])
        on = times[e['name']][0]
        a, b = int((on + HEAD_MS) * ms), int((on + s['note'] - TAIL_MS) * ms)
        meas[e['name']] = peak(mono, rate, a, b)
    marks = [meas[n][0] / BASE_HZ for n in ('MARK1', 'MARK2')]
    scale = float(np.mean(marks))
    rows = []
    for e in expect:
        f, snr = meas[e['name']]
        lle, page = e['lle_hz'] * scale, e['page_hz'] * scale
        ok_l = abs(f / lle - 1) <= TOL
        ok_p = page > 0 and abs(f / page - 1) <= TOL
        if page > 0 and abs(lle / page - 1) <= 2 * TOL:
            verdict = 'both' if ok_l else 'neither'
        else:
            verdict = 'LLE' if ok_l else 'page' if ok_p else 'neither'
        rows.append(dict(name=e['name'], group=e['group'], kind=e['kind'], params=e['params'], f=f, snr=snr,
                         lle=lle, page=page, verdict=verdict))
    return rows, None, (w, scale, marks)


def main():
    ap = argparse.ArgumentParser(description='OPZ の周波数の試験を、鳴らした WAV から測る')
    ap.add_argument('patch')
    ap.add_argument('wavs', nargs='+')
    ap.add_argument('--offline', action='store_true', help='オフライン描画の WAV。時刻表どおりに切る')
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    takes = []
    for wav in a.wavs:
        print(f"== {wav}")
        rows, why, info = judge_wav(a.patch, wav, a.offline)
        if why:
            print(f"  {why}。この録音の判定は使わない")
            continue
        w, scale, marks = info
        print(f"  クロックの比（MARK1・MARK2）：{marks[0]:.5f}・{marks[1]:.5f}、使った値 {scale:.5f}"
              + ('' if a.offline else f"、書き込み 1 件の時間 {w:.3f}ms"))
        print(f"  {'区間':6s} {'設定':28s} {'測定Hz':>9s} {'S/N':>5s} {'LLE':>9s} {'比':>7s} {'page':>9s} {'比':>7s}  判定")
        count = {}
        for r in rows:
            p = r['params']
            what = (f"ratio MUL={p[0]} FINE={p[1]} DT2={p[2]}" if r['kind'] == 'ratio'
                    else f"fixed FXR={p[0]} FXF={p[1]} FINE={p[2]}")
            pr = f"{r['f'] / r['page']:7.4f}" if r['page'] > 0 else f"{'-':>7s}"
            print(f"  {r['name']:6s} {what:28s} {r['f']:9.2f} {r['snr']:5.0f} {r['lle']:9.2f} {r['f'] / r['lle']:7.4f} "
                  f"{r['page']:9.2f} {pr}  {r['verdict']}")
            if r['group'] != 'MARK':
                count[r['verdict']] = count.get(r['verdict'], 0) + 1
        print("  区間の数（MARK を除く）：" + '、'.join(f"{k} {v}" for k, v in sorted(count.items())))
        takes.append({r['name']: r['verdict'] for r in rows})
    if len(takes) > 1:
        diff = [n for n in takes[0] if len({t[n] for t in takes}) > 1]
        print(f"== 回をまとめて：判定が回ごとに違う区間 {len(diff)}" + (f"（{'・'.join(diff)}）" if diff else ''))


if __name__ == '__main__':
    main()
