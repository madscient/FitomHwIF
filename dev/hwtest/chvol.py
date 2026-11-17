"""OPL2 のチャンネルごとの音量の試験（mkchvol.py のパッチ）を、鳴らした WAV から判定する。

    py chvol.py PATCH.json WAV [WAV ...] [--offline | --ref REF]

PATCH は patches/opl2chvol.json か patches/opl2exchvol.json。区間の位置は、最初の目印（MARK1）の音程の持続音を探して
合わせ、その後は区間ごとの立ち上がりで追う（sccmirror.py と同じ。録音の最初の音は電源を入れた音のことがある）。
--ref・--offline は sccmirror.py と同じ。

区間ごとに、発音の中ほどのスペクトルで、試す音程の窓のピークを測る。試す区間（CAR・MOD）は、直前と直後の基準の区間
（REF。CH0 のキャリア）の平均との差（rel）にする。録音の利得のゆっくりした揺れは、隣の基準との差で消える。
CH0 のキャリア自身が他と違っても見えるよう、18 区間の rel の中央値からの差（dev）で判定する。
  equal   |dev| <= EQUAL_DB
  LOWER   dev <= -STEP_DB
  HIGHER  dev >= STEP_DB
  unclear その間
  ?       S/N が SNR_DB に届かない
目印（MARK1・MARK2）が鳴っていなければ、位置合わせか録音がおかしいので、その録音の判定は使わない。
WAV を複数渡すと、録音ごとの表の後に、区間ごとの dev の平均と回ごとの幅を出す。
"""
import argparse, json, sys
from pathlib import Path
import numpy as np
import notes
import sccmirror

SNR_DB = 30.0    # 近くの床に対して、これに届かない区間は判定しない
EQUAL_DB = 0.5   # 揃っているとみなす幅。録音機の模型（既定値。利得が 1 回の中で約 1dB 揺れる）の揃った録音 3 回で、|dev| は最大 0.06dB
STEP_DB = 1.0    # 違うとみなす差。jtopl の master（PR #16 の jtopl_acc.v）の段は -2dB と -3dB
HEAD_MS, TAIL_MS = 100, 50


def level(x, rate, a, b, f):
    """区間 [a, b) の音程 f の窓のピーク（dB）と、近くの床からの高さ（dB）。窓の端の刻みの粗さを 8 倍の補間で抑える"""
    seg = x[a:b]
    n = 1 << int(np.ceil(np.log2(len(seg) * 8)))
    s, df = sccmirror.power_spectrum(seg, rate, n)
    return sccmirror.level_snr(s, df, f)


def judge_wav(patch, wav, offline, ref):
    """([(区間の注記, 種類, チャンネル, rel, dev, 判定, S/N)], 使えないときの理由（使えれば None）, 基準の大きさの幅)"""
    expect = json.loads(Path(patch).read_text(encoding='utf-8'))['_chvol']
    sched = notes.schedule(patch)
    x, rate = notes.read_wav(wav)
    x = notes.highpass(x, rate)
    if offline:
        rows, _ = notes.measure(x, rate, sched, False)
    elif ref is not None:
        rows, _ = notes.measure(x, rate, sched, False, notes.load_ref(ref))
    else:
        first = sccmirror.find_first(x, rate, expect[0]['hz'])
        if first is None:
            return [], '最初の目印（MARK1）の音が見つからない', None
        rows, _ = notes.measure(x, rate, sched, True, None, first)
    by_label = {r['label']: r for r in rows}

    lv = {}
    for e in expect:
        r = by_label.get(e['label'])
        if r is None or r.get('t_on_ms') in (None, ''):
            continue
        note = next(s for s in sched if s['label'] == e['label'])['note']
        a = int((float(r['t_on_ms']) + HEAD_MS) * rate / 1000)
        b = int((float(r['t_on_ms']) + note - TAIL_MS) * rate / 1000)
        if a >= 0 and b <= len(x) and b - a >= rate // 10:
            lv[e['label']] = level(x, rate, a, b, e['hz'])

    marks = [e for e in expect if e['kind'] == 'mark']
    if any(e['label'] not in lv or lv[e['label']][1] < sccmirror.TONE_DB for e in marks):
        return [], '目印（MARK1・MARK2）が鳴っていない', None

    refs = [(i, e) for i, e in enumerate(expect) if e['kind'] == 'ref'
            and e['label'] in lv and lv[e['label']][1] >= SNR_DB]
    out = []
    for i, e in enumerate(expect):
        if e['kind'] not in ('car', 'mod'):
            continue
        if e['label'] not in lv:
            out.append((e['label'], e['kind'], e['ch'], None, None, 'missing', None))
            continue
        lvl, snr = lv[e['label']]
        near = [lv[r['label']][0] for j, r in refs if j in (i - 1, i + 1)]
        if snr < SNR_DB or not near:
            out.append((e['label'], e['kind'], e['ch'], None, None, '?', snr))
            continue
        out.append((e['label'], e['kind'], e['ch'], lvl - float(np.mean(near)), None, None, snr))

    judged = [o[3] for o in out if o[3] is not None]
    med = float(np.median(judged)) if judged else 0.0
    result = []
    for label, kind, ch, rel, _, verdict, snr in out:
        if rel is None:
            result.append((label, kind, ch, None, None, verdict, snr))
            continue
        dev = rel - med
        if abs(dev) <= EQUAL_DB:
            verdict = 'equal'
        elif dev <= -STEP_DB:
            verdict = 'LOWER'
        elif dev >= STEP_DB:
            verdict = 'HIGHER'
        else:
            verdict = 'unclear'
        result.append((label, kind, ch, rel, dev, verdict, snr))
    ref_lv = [lv[r['label']][0] for _, r in refs]
    drift = (max(ref_lv) - min(ref_lv)) if ref_lv else None
    return result, None if result else '判定できる区間が無い', drift


def main():
    ap = argparse.ArgumentParser(description='OPL2 のチャンネルごとの音量の試験を、鳴らした WAV から判定する')
    ap.add_argument('patch')
    ap.add_argument('wavs', nargs='+')
    g = ap.add_mutually_exclusive_group()
    g.add_argument('--offline', action='store_true', help='オフライン描画の WAV。時刻表どおりに切る')
    g.add_argument('--ref', help='対照の WAV か包絡の JSON。録音の位置をこれに合わせる（notes.py の --ref）')
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    devs = {}
    for wav in a.wavs:
        print(f"== {wav}")
        result, why, drift = judge_wav(a.patch, wav, a.offline, a.ref)
        if why:
            print(f"  {why}。この録音の判定は使わない")
            continue
        if drift is not None:
            print(f"  基準（REF）の大きさの幅：{drift:.2f}dB（録音の利得の揺れ。dev はこれを隣の基準との差で除いた値）")
        print(f"  {'':5s}{'ch':>3s} {'rel':>7s} {'dev':>7s}  {'判定':8s} S/N")
        for label, kind, ch, rel, dev, verdict, snr in result:
            r = f"{rel:+7.2f}" if rel is not None else f"{'':7s}"
            d = f"{dev:+7.2f}" if dev is not None else f"{'':7s}"
            s = f"{snr:+.0f}dB" if snr is not None else ''
            print(f"  {kind.upper():5s}{ch:3d} {r} {d}  {verdict:8s} {s}")
            if dev is not None:
                devs.setdefault((kind, ch), []).append(dev)
    if len(a.wavs) > 1 and devs:
        print("== 回をまとめて（dev の平均と、回ごとの最大 − 最小）")
        for (kind, ch), v in devs.items():
            print(f"  {kind.upper():5s}{ch:3d} {np.mean(v):+7.2f} {max(v) - min(v):6.2f}  n={len(v)}")


if __name__ == '__main__':
    main()
