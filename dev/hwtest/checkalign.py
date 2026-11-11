"""notes.py の --ref の測り方を、録音を模した WAV で確かめる。

    py checkalign.py RUN_DIR [--only NAME ...]

RUN_DIR は control.py に渡したディレクトリ（out/ に対照の WAV がある）。--only は、確かめる試験の名前。対照の WAV ごとに、
頭に LEAD 秒の無音を置き、区間ごとに尻を 0〜JITTER ms 削ってずれを積み、利得 GAIN dB と雑音 NOISE dBFS を
足した WAV を作る（区間の尻を削るのは、前の音の余韻から次の音が立ち上がる形を残すため）。
これを control/*.env.json に合わせて測り、control/*.csv と比べる。

外れとして数えるもの（音の出ている区間だけ。頭の空きの区間は、直流を出すエンジンで無音と判定されないので外す）：
  発音の位置   正解からのずれと、対照の側のずれの差が TOL_T ms を超える
  f0・fnear   TOL_F Hz を超える（注記に周波数がある、打楽器でない区間）
  peak・rms   GAIN を引いて TOL_DB を超える（-60dBFS より大きい区間）
  pan         TOL_DB を超える（|pan| が 30dB 未満の区間）
"""
import csv, sys, wave
from pathlib import Path
import numpy as np
import notes
from targets import TARGETS, only_from_argv

HERE = Path(__file__).resolve().parent
LEAD, JITTER, GAIN, NOISE = 0.337, 12, -12.0, -70.0
TOL_T, TOL_F, TOL_DB = 25, 0.5, 1.0


def fake(x, rate, sched, seed):
    rng = np.random.default_rng(seed)
    ms = rate / 1000
    parts, truth, pos = [np.zeros((int(LEAD * rate), 2))], [], int(LEAD * rate)
    for i, s in enumerate(sched):
        a = int(s['t_on'] * ms)
        b = int((s['t_on'] + s['note'] + s['rest']) * ms) if i + 1 < len(sched) else len(x)
        if i + 1 < len(sched):
            b -= int(rng.uniform(0, JITTER) * ms)
        truth.append(pos / ms)
        parts.append(x[a:b])
        pos += b - a
    y = np.concatenate(parts) * 10 ** (GAIN / 20)
    y += rng.normal(0, 10 ** (NOISE / 20), y.shape)
    return np.round(np.clip(y, -1, 1 - 1 / 32768) * 32768) / 32768, truth


def num(r, k):
    try:
        return float(r[k])
    except (ValueError, KeyError, TypeError):
        return None


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    run = Path(sys.argv[1])
    total = 0
    only = only_from_argv(sys.argv)
    for chip, (patch, _, engines) in TARGETS.items():
        if only and chip not in only:
            continue
        sched = notes.schedule(HERE / 'patches' / f'{patch}.json')
        for k, eng in enumerate(engines):
            name = f'{eng}_{chip}'
            x, rate = notes.read_wav(run / 'out' / f'{name}.wav')
            y, truth = fake(x, rate, sched, k + 1)
            ref = notes.load_ref(HERE / 'control' / f'{name}.env.json')
            rows, _ = notes.measure(y, rate, sched, False, ref)
            ctl = list(csv.DictReader(open(HERE / 'control' / f'{name}.csv', encoding='utf-8')))
            bad, tmax = [], 0.0
            for i, (c, r, s) in enumerate(zip(ctl, rows, sched)):
                if c['silent'] or r.get('silent') or c['label'].startswith('lead'):
                    continue
                te = (r['t_on_ms'] - truth[i]) - (float(c['t_on_ms']) - s['t_on'])
                tmax = max(tmax, abs(te))
                msg = [f't{te:+.0f}'] if abs(te) > TOL_T else []
                tonal = 'Hz' in c['label'] and '~' not in c['label']
                for key in ('f0', 'fnear'):
                    a, b = num(c, key), r.get(key)
                    if tonal and a is not None and b is not None and abs(a - b) > TOL_F:
                        msg.append(f'{key} {a}->{b}')
                for key in ('peak', 'rms'):
                    a, b = num(c, key), r.get(key)
                    if a is not None and b is not None and a > -60 and abs(b - a - GAIN) > TOL_DB:
                        msg.append(f'{key} {a}->{b}')
                a, b = num(c, 'pan'), r.get('pan')
                if a is not None and b is not None and abs(a) < 30 and abs(a - b) > TOL_DB:
                    msg.append(f'pan {a}->{b}')
                if msg:
                    bad.append(f"ch{c['ch']}: " + ', '.join(msg))
            total += len(bad)
            print(f'{name:22} 位置のずれの最大 {tmax:5.1f} ms  外れ {len(bad)}')
            for m in bad:
                print('    ', m)
    print('外れの合計', total)


if __name__ == '__main__':
    main()
