"""SCC のミラーの試験（mksccmirror.py のパッチ）を、鳴らした WAV から判定する。

    py sccmirror.py PATCH.json WAV [WAV ...] [--offline | --ref REF]

PATCH は patches/sccmirror.json か patches/sccexmirror.json。WAV は、そのパッチを鳴らした録音（実機）。
区間の位置は、最初の区間 S1（どちらの見込みでも同じ音程で鳴る）の音程の持続音を探して合わせ、その後は notes.py の
--align と同じく区間ごとの立ち上がりで追う。録音の最初の音で合わせないのは、実機の録音では電源を入れた音が S1 より前に
入るため。--ref は notes.py の --ref と同じで、対照の WAV か包絡の JSON に合わせる。--offline はオフライン描画の WAV
（対照など）で、時刻表どおりに切る。WAV を複数渡すと、録音ごとに判定する。

区間ごとに、パッチの "_sccmirror" に書いた 2 つの見込み（ミラーが効く・効かない）の音程それぞれについて、
発音の中ほどのスペクトルで、音程の窓のピークが同じ区間のスペクトルの近くの床（音程の ±BAND の中央値。窓の付近は除く）
より TONE_DB 以上高く、基準の区間（S1・S6）の音の REL_DB 以内にあれば、その音が鳴っているとみなす。
床を同じ区間から取るのは、電源を入れる前と後で録音の床が変わるため（MSE や Y8960 の電源が入ると 20〜25dB 上がる）。
基準の音と比べるのは、ハムの線（床より 30〜40dB 高い）と、雑音の無い描画の数値の残りかすを音と数えないため。
見込みが「無音」のときは、もう一方の音程が無いことで判定する。基準の区間が鳴っていなければ、位置合わせか録音が
おかしいので、判定を出さずにそう書く。
"""
import argparse, json, sys
from pathlib import Path
import numpy as np
import notes

TONE_DB = 24.0   # 近くの床に対して、これ以上高いピークを音とみなす。実機の録音で、雑音だけの窓は最大 +12dB、鳴っている音は最小 +37dB
REL_DB = 20.0    # 基準の区間の音から、これ以内のものだけを音とみなす（同じ音量 15 で書くので、鳴れば同じくらい）
TOL = 0.015      # 音程の窓（比）。50Hz のハムの倍音（200・300・450Hz）が隣の見込みの窓に入らない幅
BAND = 0.3       # 近くの床を取る幅（比）。どの区間でも、鳴りうるもう一方の音程はこの外にある
HEAD_MS, TAIL_MS = 100, 50
FIND_FRAME_MS, FIND_HOP_MS, FIND_HOLD_MS = 100, 20, 300  # S1 を探す枠・刻み・持続


def power_spectrum(x, rate, nfft=None):
    """Hann 窓の平均電力のスペクトル（長さに依らない尺度）と周波数の刻み"""
    m = x.mean(axis=1) if x.ndim == 2 else x
    w = np.hanning(len(m))
    n = max(nfft or len(m), len(m))
    s = np.abs(np.fft.rfft(m * w, n)) ** 2 / np.sum(w ** 2)
    return s, rate / n


def level_snr(s, df, f):
    """音程 f の窓のピーク（dB）と、近くの床からの高さ（dB）"""
    lo, hi = int(f * (1 - TOL) / df), int(f * (1 + TOL) / df) + 1
    lv = 10 * np.log10(np.max(s[lo:hi]) + 1e-30)
    a, b = int(f * (1 - BAND) / df), int(f * (1 + BAND) / df) + 1
    c, d = int(f * (1 - 3 * TOL) / df), int(f * (1 + 3 * TOL) / df) + 1
    near = np.concatenate([s[a:c], s[d:b]])
    return lv, lv - 10 * np.log10(np.median(near) + 1e-30)


def find_first(x, rate, f):
    """音程 f の持続音（近くの床より TONE_DB 以上が FIND_HOLD_MS 続く）が始まる位置（サンプル）。無ければ None"""
    n, hop = int(FIND_FRAME_MS * rate / 1000), int(FIND_HOP_MS * rate / 1000)
    hold = FIND_HOLD_MS // FIND_HOP_MS
    run = 0
    for i, a in enumerate(range(0, len(x) - n, hop)):
        s, df = power_spectrum(x[a:a + n], rate, 8192)
        run = run + 1 if level_snr(s, df, f)[1] >= TONE_DB else 0
        if run >= hold:
            return (i - hold + 1) * hop
    return None


def judge_wav(patch, wav, offline, ref):
    expect = json.loads(Path(patch).read_text(encoding='utf-8'))['_sccmirror']
    sched = notes.schedule(patch)
    x, rate = notes.read_wav(wav)
    x = notes.highpass(x, rate)
    refs = [e for e in expect if e['mirrored_hz'] == e['not_mirrored_hz']]
    if offline:
        rows, _ = notes.measure(x, rate, sched, False)
    elif ref is not None:
        rows, _ = notes.measure(x, rate, sched, False, notes.load_ref(ref))
    else:
        first = find_first(x, rate, refs[0]['mirrored_hz'])
        if first is None:
            return [('missing', '最初の区間の音が見つからない', e['label']) for e in expect]
        rows, _ = notes.measure(x, rate, sched, True, None, first)
    by_label = {r['label']: r for r in rows}

    spectra = {}
    for e in expect:
        r = by_label.get(e['label'])
        if r is None or r.get('t_on_ms') in (None, ''):
            continue
        note = next(s for s in sched if s['label'] == e['label'])['note']
        a = int((float(r['t_on_ms']) + HEAD_MS) * rate / 1000)
        b = int((float(r['t_on_ms']) + note - TAIL_MS) * rate / 1000)
        if a < 0 or b > len(x) or b - a < rate // 10:
            continue
        spectra[e['label']] = power_spectrum(x[a:b], rate)

    def level(label, f):
        s, df = spectra[label]
        return level_snr(s, df, f)

    ref_ok = [e for e in refs if e['label'] in spectra and level(e['label'], e['mirrored_hz'])[1] >= TONE_DB]
    if not ref_ok:
        return [('reference NG' if e in refs else 'missing', '基準の区間が鳴っていない', e['label']) for e in expect]
    ref_lv = max(level(e['label'], e['mirrored_hz'])[0] for e in ref_ok)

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
