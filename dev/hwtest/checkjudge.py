"""録音機の模型（recsim.py）で、notes.py と compare.py の判定を端から端まで確かめる。

    py checkjudge.py RUN_DIR [--quick] [--only NAME ...]

RUN_DIR は control.py に渡したディレクトリ（out/ に対照の WAV がある）。
--only は、確かめる試験の名前（control.py の --only で描いたものだけを確かめるとき）。最後に書く。

  正常：対照の各エンジンの WAV を、録音機の模型で 3 回録り（回ごとに雑音・ふらつき・ずれの乱数を替える）、
        判定する。印 * が 0 であることを見る
  壊す：各チップの最初のエンジンの WAV の 1 区間を壊してから録り、その区間・その欄に印が出ることを見る
        （音程 +1%、音量 −6dB、無音、定位の左右の入れ替え）。無音は、その区間のどの欄の印でもよい
  全体：WAV 全体の音程を +0.16% にして録り、印が出ずに、全体の音程の比が、壊さずに録ったときの 1.0016 倍
        （±0.02%）に出ることを見る
  その他：44.1kHz で録る、1 回だけ録る、の 2 通りで印が出ないことを見る
  悪い録音機（BAD：ハム −50dBFS、白色雑音 −70dBFS、ふらつき ±1dB、ずれ 0〜20ms、クロック −300ppm）：
        正常で印が出ず、音量 −6dB の区間に印が出ることを見る
--quick は、正常をチップごとに最初のエンジンだけにする。
"""
import sys
from dataclasses import replace
from pathlib import Path
import numpy as np
import notes, compare, recsim
from targets import TARGETS, only_from_argv

HERE = Path(__file__).resolve().parent
SLOT = 3         # 壊す区間（頭の空きの次から 3 つ目）
PAN_SLOT = {'OPNA': 1, 'OPL4': 1, 'OPN2_8M': 1, 'OPL3': 1}   # 片側に振り切った区間（どれも L だけ）
BAD = recsim.Recorder(hum_db=-50, white_db=-70, wander_db=1.0, jitter_ms=20, ppm=-300)


def takes_of(x, rate, chip, eng, rec, seeds):
    patch = TARGETS[chip][0]
    sched = notes.schedule(HERE / 'patches' / f'{patch}.json')
    ref = notes.load_ref(HERE / 'control' / f'{eng}_{chip}.env.json')
    out = []
    for sd in seeds:
        y, r, _ = recsim.record(x, rate, sched, rec, sd)
        rows, _ = notes.measure(y, r, sched, False, ref)
        # CSV を経たときと同じ形（全欄、値は文字列、無い値は空）にする
        out.append([{k: ('' if row.get(k) is None else str(row.get(k, ''))) for k in notes.COLS} for row in rows])
    return out


def slot_range(sched, i, rate, rest=False):
    s = sched[i]
    a = int(s['t_on'] * rate / 1000)
    return a, int((s['t_on'] + s['note'] + (s['rest'] if rest else 0)) * rate / 1000)


def resample(x, k):
    n = len(x)
    t = np.arange(int((n - 1) / k)) * k
    return np.stack([np.interp(t, np.arange(n), x[:, c]) for c in (0, 1)], axis=1)


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    run = Path(sys.argv[1])
    quick = '--quick' in sys.argv
    only = only_from_argv(sys.argv)
    rec = recsim.Recorder()
    fails = 0

    def check(title, chip, eng, x, rate, rec, seeds, expect):
        nonlocal fails
        tk = takes_of(x, rate, chip, eng, rec, seeds)
        out, flagged, undecided, info = compare.judge(chip, tk)
        marks = [(o[0], o[2]) for o in out if o[5] == '*']
        ok = expect(marks, info)
        fails += not ok
        print(f'{"OK " if ok else "NG "} {title:34} 印 {flagged:2} 判定できない {undecided:2} 比 {info["ratio"]:.5f}'
              + (f'  印の所 {marks}' if marks else ''))

    for chip, (patch, _, engines) in TARGETS.items():
        if only and chip not in only:
            continue
        sched = notes.schedule(HERE / 'patches' / f'{patch}.json')
        for eng in (engines[:1] if quick else engines):
            x, rate = notes.read_wav(run / 'out' / f'{eng}_{chip}.wav')
            check(f'正常 {eng}_{chip}', chip, eng, x, rate, rec, (1, 2, 3), lambda m, i: not m)
        eng = engines[0]
        x, rate = notes.read_wav(run / 'out' / f'{eng}_{chip}.wav')
        ch = str(sched[SLOT]['ch'])
        tonal = 'Hz' in sched[SLOT]['label'] and '~' not in sched[SLOT]['label']

        if tonal:
            y = x.copy()
            a, b = slot_range(sched, SLOT, rate)
            y[a:b] = resample(x[a:b + (b - a) // 50], 1.01)[:b - a]
            check(f'壊す 音程+1% {chip} ch{ch}', chip, eng, y, rate, rec, (4, 5, 6),
                  lambda m, i: (ch, 'fnear') in m and all(c == ch for c, _ in m))
        y = x.copy()
        a, b = slot_range(sched, SLOT, rate)
        y[a:b] *= 0.5
        check(f'壊す 音量-6dB {chip} ch{ch}', chip, eng, y, rate, rec, (4, 5, 6),
              lambda m, i: (ch, 'rel') in m and all(c == ch for c, _ in m))
        y = x.copy()
        a, b = slot_range(sched, SLOT, rate, rest=True)
        y[a:b] = 0
        # 余韻が次の区間に残るチップでは、無音にした区間も前の音の余韻で「鳴る」ので、音量の印になる
        check(f'壊す 無音 {chip} ch{ch}', chip, eng, y, rate, rec, (4, 5, 6),
              lambda m, i: any(c == ch for c, _ in m) and all(c == ch for c, _ in m))
        if chip in PAN_SLOT:
            j = PAN_SLOT[chip]
            cj = str(sched[j]['ch'])
            y = x.copy()
            a, b = slot_range(sched, j, rate)
            y[a:b] = y[a:b, ::-1]
            check(f'壊す 左右 {chip} ch{cj}', chip, eng, y, rate, rec, (4, 5, 6),
                  lambda m, i: (cj, 'pan') in m)
        # 期待する比は、壊さずに録ったときの比（対照のエンジンの中央値からのずれと録音機のクロックを含む）の 1.0016 倍
        base = compare.judge(chip, takes_of(x, rate, chip, eng, rec, (7, 8, 9)))[3]['ratio']
        check(f'全体 音程+0.16% {chip}', chip, eng, resample(x, 1.0016), rate, rec, (7, 8, 9),
              lambda m, i: not m and abs(i['ratio'] / (base * 1.0016) - 1) < 0.0002)
        check(f'44.1kHz {chip}', chip, eng, x, rate, replace(rec, out_rate=44100), (10, 11, 12),
              lambda m, i: not m)
        check(f'1 回だけ {chip}', chip, eng, x, rate, rec, (13,), lambda m, i: not m)
        check(f'悪い録音機 正常 {chip}', chip, eng, x, rate, BAD, (21, 22, 23), lambda m, i: not m)
        y = x.copy()
        a, b = slot_range(sched, SLOT, rate)
        y[a:b] *= 0.5
        check(f'悪い録音機 音量-6dB {chip} ch{ch}', chip, eng, y, rate, BAD, (31, 32, 33),
              lambda m, i: (ch, 'rel') in m and all(c == ch for c, _ in m))
    print('NG の数', fails)


if __name__ == '__main__':
    main()
