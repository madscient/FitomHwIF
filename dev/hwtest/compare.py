"""実機の録音を測った CSV（1 回以上）を、対照（control/*_<CHIP>.csv）のエンジンの幅と比べる。

    py compare.py CHIP TAKE1.csv [TAKE2.csv ...] [--all]

TAKE*.csv は、同じパッチを録った別々の回を notes.py で、control/<エンジン>_<CHIP>.env.json を --ref にして
測ったもの。録音機と再生に由来する揺らぎは、回ごとの幅として測り、許容に足す。2 回以上録ることを勧める
（1 回では揺らぎを測れず、固定の許容だけで判定する）。

区間の音量と定位：音程のある区間は、その音の周波数のピークで取った値（fnear_lvl・fnear_snr、pan_near・snr_nL・
snr_nR）を使う。前の音の余韻やハムが重なっても動かない。打楽器の区間は peak_nc・peak_snr と、発音の頭で取った
pan_head・snr_hL・snr_hR を使う（中ほどではもう消えている）。

判定の手順：
  1. 音量の基準を揃える。対照は、エンジンごとに、最初のエンジンとの区間ごとの差の中央値を引く（エンジンで
     音量の基準が違うため）。実機は、回ごとに、対照の中ほど（エンジンの中央値）との区間ごとの差の中央値を
     録音の利得とみなして引く。中央値なので、壊れた区間が 1 つあっても基準は動かない。S/N が SNR_LEVEL に
     届かない区間と飽和した区間は、基準にも比較にも使わない
  2. 全区間に共通の音程の比（ratio）を先に取る：音程のある区間の、実機の fnear ÷ 対照の fnear の中央値。
     チップのクロック（MGA の CLOCK 端子を使うカートリッジ）と録音機のクロックの積で、区間ごとの外れとは別に出す。
     区間ごとの音程は ratio で割ってから比べる。S/N が SNR_PITCH に届かない値は使わない。全区間が一様にずれた
     チップは区間ごとの印にならないので、ratio そのものが ±TOL_F を超えたら全体の行に印 * を付ける（区間の印の数には
     数えない）。録音機のクロックのずれ（通常 ±0.02% 以下）と、MGA の CLOCK 端子のずれの見込み（約 −0.05%）は、
     これより小さい
  3. 対照の幅（エンジンの最小〜最大）から、許容 + 回ごとの幅（最大 − 最小）より外れたら印 *：
       音程   TOL_F（相対）          音量（rel）   TOL_DB
       pan    TOL_DB。ただし対照のエンジンがどれも |pan| ≥ HARD_PAN（片側に振り切り）なら、向きが同じで、
              分離が min(HARD_SEP, 大きい側の S/N − 6) 以上あれば合格。小さい側は雑音の床に沈むので数値で比べない
  4. 鳴る・鳴らない：区間の見込みの S/N を、その回の「S/N − 揃えた音量」の中央値に、対照の揃えた音量を足して出す。
       - 対照がどれも鳴る区間で、実機の S/N が SNR_LEVEL に届かない回がある：見込みが SNR_LEVEL + 6 以上なら
         「鳴らない」*、届かなければ雑音の床に沈んだだけかもしれないので「判定できない」?
       - 対照がどれも鳴らない（中ほどより QUIET_DB 小さい）区間で、実機が鳴っている：「鳴った」*。
         鳴っていなくても、中ほどより QUIET_DB 小さい音の見込みの S/N が SNR_LEVEL に届かなければ ?
  5. 飽和（clip > 0）した区間は、音量・定位を「判定できない」とする
打楽器・雑音の区間（注記に周波数が無いか「~」付き）は、音程を比べない。
"""
import argparse, csv, statistics, sys
from pathlib import Path
from targets import TARGETS

HERE = Path(__file__).resolve().parent
TOL_F = 0.003
TOL_DB = 3.0
SNR_LEVEL = 10.0
SNR_PITCH = 20.0
HARD_PAN = 30.0
HARD_SEP = 20.0
QUIET_DB = 40.0


def num(r, k):
    try:
        return float(r[k])
    except (ValueError, KeyError, TypeError):
        return None


def is_lead(r):
    return r['label'].startswith('lead')


def is_tonal(r):
    return 'Hz' in r['label'] and '~' not in r['label']


def level(r, tonal):
    """(音量, S/N)。対照では雑音の床がデジタルの無音なので peak_nc は peak と同じになる。"""
    if r['silent']:
        return None, None
    if tonal:
        return num(r, 'fnear_lvl'), num(r, 'fnear_snr')
    v = num(r, 'peak_nc')
    return (v if v is not None else num(r, 'peak')), num(r, 'peak_snr')


def med(xs, default=0.0):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else default


def load(path):
    return list(csv.DictReader(open(path, encoding='utf-8')))


def judge(chip, takes, ctl=None):
    """takes：回ごとの行のリスト。戻り値：(出力の行, 印の数, 判定できない数, 全体の情報)。"""
    engines = TARGETS[chip][2]
    if ctl is None:
        ctl = {e: load(HERE / 'control' / f'{e}_{chip}.csv') for e in engines}
    cs_all = [ctl[e] for e in engines]
    n = len(cs_all[0])
    for t in takes:
        if len(t) != n:
            raise SystemExit(f'区間の数が違う（実機 {len(t)}、対照 {n}）。パッチが同じか見る')
    slots = [i for i in range(n) if not is_lead(cs_all[0][i])]
    tonal = {i: is_tonal(cs_all[0][i]) for i in slots}

    # 1. 対照の音量の基準を揃える
    raw = [{i: level(c[i], tonal[i])[0] for i in slots} for c in cs_all]
    ok = lambda v: v is not None and v > -100
    cn = []
    for e in range(len(engines)):
        g = med([raw[e][i] - raw[0][i] for i in slots if ok(raw[e][i]) and ok(raw[0][i])])
        cn.append({i: raw[e][i] - g if ok(raw[e][i]) else None for i in slots})
    cmid = {i: med([cn[e][i] for e in range(len(engines))], None) for i in slots}
    center = med([cmid[i] for i in slots])

    # 1. 実機の回ごとの利得と、S/N の見込みの基準
    hn, hs_snr, k_snr, clipped = [], [], [], {i: False for i in slots}
    for t in takes:
        vals = {i: level(t[i], tonal[i]) for i in slots}
        for i in slots:
            clipped[i] |= int(t[i]['clip'] or 0) > 0
        rel_ok = lambda i: vals[i][0] is not None and vals[i][1] is not None and vals[i][1] >= SNR_LEVEL \
            and not int(t[i]['clip'] or 0) and cmid[i] is not None
        g = med([vals[i][0] - cmid[i] for i in slots if rel_ok(i)])
        hn.append({i: vals[i][0] - g if rel_ok(i) else None for i in slots})
        hs_snr.append({i: vals[i][1] for i in slots})
        # 揃えた音量 0 のときの S/N。音程のある区間と打楽器で雑音の見方が違うので分ける
        k_snr.append({tt: med([vals[i][1] - (vals[i][0] - g) for i in slots if tonal[i] == tt and rel_ok(i)], None)
                      for tt in (True, False)})

    # 2. 全体の音程の比
    ratios = []
    for i in slots:
        if not tonal[i]:
            continue
        cv = [num(c[i], 'fnear') for c in cs_all if num(c[i], 'fnear')]
        if not cv:
            continue
        mid = statistics.median(cv)
        for t in takes:
            hv, s = num(t[i], 'fnear'), num(t[i], 'fnear_snr')
            if hv and s is not None and s >= SNR_PITCH:
                ratios.append(hv / mid)
    ratio = statistics.median(ratios) if ratios else 1.0

    out, flagged, undecided = [], 0, 0

    def emit(r0, key, hv, rng, mark):
        nonlocal flagged, undecided
        flagged += mark == '*'
        undecided += mark == '?'
        out.append((r0['ch'], r0['label'][:30], key, hv, rng, mark))

    def expect_snr(ti, lvl, tt):
        k = k_snr[ti][tt]
        return None if k is None or lvl is None else k + lvl

    for i in slots:
        c0 = cs_all[0][i]
        cs = [c[i] for c in cs_all]
        hs = [t[i] for t in takes]
        tt = tonal[i]
        cvals = [cn[e][i] for e in range(len(engines))]

        # 4. 鳴る・鳴らない
        c_sound = [v is not None and v > center - QUIET_DB for v in cvals]
        h_snr = [hs_snr[ti][i] for ti in range(len(takes))]
        h_sound = [s is not None and s >= SNR_LEVEL for s in h_snr]
        if all(c_sound) and not all(h_sound):
            ex = [expect_snr(ti, min(cvals), tt) for ti in range(len(takes))]
            ex = min(ex) if None not in ex else None
            mark = '*' if ex is not None and ex >= SNR_LEVEL + 6 else '?'
            emit(c0, 'sound', 'no', 'yes' + (f'（見込みの S/N {ex:.0f}dB）' if ex is not None else ''), mark)
            continue
        if not any(c_sound):
            loud = [hn[ti][i] is not None and hn[ti][i] > center - QUIET_DB for ti in range(len(takes))]
            ex = [expect_snr(ti, center - QUIET_DB, tt) for ti in range(len(takes))]
            if any(loud):
                emit(c0, 'sound', 'yes', 'no', '*')
            elif None in ex or min(ex) < SNR_LEVEL:
                emit(c0, 'sound', 'no?', 'no', '?')
            else:
                emit(c0, 'sound', 'no', 'no', '')
            continue
        if not all(c_sound):
            emit(c0, 'sound', '/'.join('y' if s else 'n' for s in h_sound), 'エンジンで食い違う', '')
            continue

        # 3. 音量
        if clipped[i]:
            emit(c0, 'rel', 'clip', '', '?')
        else:
            hv = [hn[ti][i] for ti in range(len(takes)) if hn[ti][i] is not None]
            if not hv:
                emit(c0, 'rel', 'S/N', '', '?')
            else:
                m, w = statistics.median(hv), max(hv) - min(hv)
                lo, hi = min(cvals) - center, max(cvals) - center
                m -= center
                bad = m < lo - TOL_DB - w or m > hi + TOL_DB + w
                emit(c0, 'rel', f'{m:+.1f} ±{w / 2:.1f}', f'{lo:+.1f} .. {hi:+.1f}', '*' if bad else '')

        # 2・3. 音程
        if tt:
            for key in ('f0', 'fnear'):
                cv = [num(c, key) for c in cs if num(c, key)]
                hv = [num(h, key) / ratio for h in hs
                      if num(h, key) and num(h, f'{key}_snr') is not None and num(h, f'{key}_snr') >= SNR_PITCH]
                if not cv:
                    continue
                if not hv:
                    emit(c0, key, 'S/N', '', '?')
                    continue
                m, w = statistics.median(hv), max(hv) - min(hv)
                lo, hi = min(cv), max(cv)
                tol = TOL_F * hi + w
                emit(c0, key, f'{m:.2f}', f'{lo:.2f} .. {hi:.2f}', '*' if m < lo - tol or m > hi + tol else '')

        # 3. 定位
        if clipped[i]:
            emit(c0, 'pan', 'clip', '', '?')
            continue
        pk, *sk = ('pan_near', 'snr_nL', 'snr_nR') if tt else ('pan_head', 'snr_hL', 'snr_hR')
        cp = [num(c, pk) for c in cs]
        if None in cp:
            continue
        hard = all(abs(p) >= HARD_PAN for p in cp) and len({p > 0 for p in cp}) == 1
        vals = [(num(h, pk), num(h, sk[0]), num(h, sk[1])) for h in hs]
        vals = [v for v in vals if None not in v]
        if not vals:
            emit(c0, 'pan', 'S/N', '', '?')
            continue
        if hard:
            sign = cp[0] > 0
            need = [min(HARD_SEP, max(sl, sr) - 6) for p, sl, sr in vals]
            good = all((p > 0) == sign and abs(p) >= nd for (p, sl, sr), nd in zip(vals, need))
            emit(c0, 'pan', '/'.join(f'{p:+.0f}' for p, _, _ in vals),
                 f'{"R" if sign else "L"} だけ（{min(need):.0f}dB 以上）', '' if good else '*')
        else:
            good = [p for p, sl, sr in vals if min(sl, sr) >= SNR_LEVEL]
            if not good:
                emit(c0, 'pan', 'S/N', '', '?')
                continue
            m, w = statistics.median(good), max(good) - min(good)
            lo, hi = min(cp), max(cp)
            emit(c0, 'pan', f'{m:+.1f}', f'{lo:+.1f} .. {hi:+.1f}',
                 '*' if m < lo - TOL_DB - w or m > hi + TOL_DB + w else '')

    info = dict(takes=len(takes), ratio=ratio, ratio_n=len(ratios),
                ratio_spread=(max(ratios) - min(ratios)) if ratios else 0.0,
                floors=[num(t[0], 'floor') for t in takes], k_snr=k_snr)
    return out, flagged, undecided, info


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('chip')
    ap.add_argument('takes', nargs='+')
    ap.add_argument('--all', action='store_true', help='印の無い行も出す')
    ap.add_argument('--control', help='対照の CSV のディレクトリ（control.py --out で描いたもの）。省くと control/')
    a = ap.parse_args()
    takes = [load(p) for p in a.takes]
    ctl = None
    if a.control:
        ctl = {e: load(Path(a.control) / f'{e}_{a.chip}.csv') for e in TARGETS[a.chip][2]}
    out, flagged, undecided, info = judge(a.chip, takes, ctl)
    print(f'対照：{" / ".join(TARGETS[a.chip][2])}　録音：{info["takes"]} 回')
    if info['takes'] < 2:
        print('  1 回だけなので、揺らぎを測れていない。固定の許容だけで判定した')
    print(f'  雑音の床 {info["floors"]} dBFS')
    r = info['ratio']
    print(f'  全体の音程の比 {r:.5f}（{(r - 1) * 100:+.3f}%、{info["ratio_n"]} 点、幅 {info["ratio_spread"] * 100:.3f}%）。'
          f'チップのクロックと録音機のクロックの積 {"*" if abs(r - 1) > TOL_F else ""}')
    print('ch  label                          | key    | 実機            | 対照の幅')
    for ch, label, key, hv, rng, mark in out:
        if a.all or mark:
            print(f'{ch:>3} {label:30} | {key:6} | {str(hv):15} | {rng} {mark}')
    print(f'印 * {flagged}、判定できない ? {undecided}')


if __name__ == '__main__':
    main()
