"""SCC のミラーの試験（mksccmirror.py のパッチ）を、鳴らした WAV から判定する。

    py sccmirror.py PATCH.json WAV [WAV ...] [--offline | --ref REF]

PATCH は patches/sccmirror.json か patches/sccexmirror.json。WAV は、そのパッチを鳴らした録音（実機）。
区間の位置は notes.py の --align と同じ測り方で探す（最初の区間 S1 はどちらの見込みでも鳴るので、位置合わせに使える）。
--ref は notes.py の --ref と同じで、対照の WAV か包絡の JSON に合わせる（雑音やハムで最初の発音を取り違えるとき）。
--offline はオフライン描画の WAV（対照など）で、時刻表どおりに切る。WAV を複数渡すと、録音ごとに判定する。

区間ごとに、パッチの "_sccmirror" に書いた 2 つの見込み（ミラーが効く・効かない）の音程それぞれについて、
発音の中ほどのスペクトルのピークが、再生の前の雑音のスペクトルより TONE_DB 以上高く、基準の区間（S1・S6。どちらの
見込みでも同じ音量で鳴る）の音の REL_DB 以内にあれば、その音が鳴っているとみなす。区間で最も大きなピークを拾う形に
しないのは、無音の区間でハムを拾うため。基準の音と比べるのは、雑音の無い描画では数値の残りかすも雑音より上に出るため。
見込みが「無音」のときは、もう一方の音程が無いことで判定する。基準の区間が鳴っていなければ、位置合わせか録音が
おかしいので、判定を出さずにそう書く。
"""
import argparse, json, sys
from pathlib import Path
import numpy as np
import notes

TONE_DB = 10.0   # 雑音のスペクトルに対して、これ以上高いピークを音とみなす
REL_DB = 20.0    # 基準の区間の音から、これ以内のものだけを音とみなす（同じ音量 15 で書くので、鳴れば同じくらい）
TOL = 0.015      # 音程の窓（比）。50Hz のハムの倍音（200・300・450Hz）が隣の見込みの窓に入らない幅
HEAD_MS, TAIL_MS = 100, 50


def power_spectrum(x, rate):
    """Hann 窓の平均電力のスペクトル（長さに依らない尺度）と周波数の刻み"""
    m = x.mean(axis=1) if x.ndim == 2 else x
    w = np.hanning(len(m))
    s = np.abs(np.fft.rfft(m * w)) ** 2 / np.sum(w ** 2)
    return s, rate / len(m)


def level_db(s, df, f, tol):
    lo, hi = int(f * (1 - tol) / df), int(f * (1 + tol) / df) + 1
    return 10 * np.log10(np.max(s[lo:hi]) + 1e-30)


def judge_wav(patch, wav, offline, ref):
    expect = json.loads(Path(patch).read_text(encoding='utf-8'))['_sccmirror']
    sched = notes.schedule(patch)
    x, rate = notes.read_wav(wav)
    x = notes.highpass(x, rate)
    rows, _ = notes.measure(x, rate, sched, not offline and ref is None, notes.load_ref(ref) if ref else None)
    by_label = {r['label']: r for r in rows}
    first = min(float(r['t_on_ms']) for r in rows if r['label'] in {e['label'] for e in expect})
    noise = x[:max(int((first - 100) * rate / 1000), 1)]

    spectra = {}
    for e in expect:
        r = by_label.get(e['label'])
        if r is None or r.get('t_on_ms') in (None, ''):
            continue
        note = next(s for s in sched if s['label'] == e['label'])['note']
        a = int((float(r['t_on_ms']) + HEAD_MS) * rate / 1000)
        b = int((float(r['t_on_ms']) + note - TAIL_MS) * rate / 1000)
        seg = x[a:b]
        n = len(seg)
        s, df = power_spectrum(seg, rate)
        ns, _ = power_spectrum(noise[:n] if len(noise) >= n else np.pad(noise, ((0, n - len(noise)), (0, 0))), rate)
        spectra[e['label']] = (s, ns, df)

    def level(label, f):
        s, ns, df = spectra[label]
        lv = level_db(s, df, f, TOL)
        return lv, lv - level_db(ns, df, f, TOL)

    refs = [e for e in expect if e['mirrored_hz'] == e['not_mirrored_hz'] and e['label'] in spectra]
    ref_lv = max((level(e['label'], e['mirrored_hz'])[0] for e in refs), default=None)
    if ref_lv is None:
        return [('missing', '基準の区間が見つからない', e['label']) for e in expect]

    out = []
    for e in expect:
        if e['label'] not in spectra:
            out.append(('missing', 'この区間が見つからない', e['label']))
            continue

        def tone(f):
            if f is None:
                return None, None
            lv, snr = level(e['label'], f)
            return lv >= ref_lv - REL_DB and snr >= TONE_DB, snr

        yes, yes_snr = tone(e['mirrored_hz'])
        no, no_snr = tone(e['not_mirrored_hz'])
        if e['mirrored_hz'] == e['not_mirrored_hz']:
            verdict = 'reference ok' if yes else 'reference NG'
        elif e['not_mirrored_hz'] is None:
            verdict = 'MIRRORED' if yes else 'NOT mirrored'
        elif yes and not no:
            verdict = 'MIRRORED'
        elif no and not yes:
            verdict = 'NOT mirrored'
        else:
            verdict = 'unclear'
        detail = f"{e['mirrored_hz']:.0f}Hz {yes_snr:+.0f}dB"
        if no_snr is not None and e['not_mirrored_hz'] != e['mirrored_hz']:
            detail += f" / {e['not_mirrored_hz']:.0f}Hz {no_snr:+.0f}dB"
        out.append((verdict, detail, e['label']))
    return out


def main():
    ap = argparse.ArgumentParser(description='SCC のミラーの試験を、鳴らした WAV から判定する')
    ap.add_argument('patch')
    ap.add_argument('wavs', nargs='+')
    g = ap.add_mutually_exclusive_group()
    g.add_argument('--offline', action='store_true', help='オフライン描画の WAV。時刻表どおりに切る')
    g.add_argument('--ref', help='対照の WAV か包絡の JSON。録音の位置をこれに合わせる（notes.py の --ref）')
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    for wav in a.wavs:
        print(f"== {wav}")
        result = judge_wav(a.patch, wav, a.offline, a.ref)
        if any(v in ('reference NG', 'missing') for v, _, _ in result):
            print("  基準の区間（S1・S6）が鳴っていない。位置合わせか録音がおかしいので、この録音の判定は使わない")
        for verdict, detail, label in result:
            print(f"  {verdict:13s} {detail:26s} {label.split(';')[0]}")


if __name__ == '__main__':
    main()
