"""録音機（と MGA・カートリッジのアナログ段）の無音を録った WAV から、雑音の性質を出す。

    py recorder.py SILENCE.wav [--chip CHIP]

試験の前に、つないだ状態で何も鳴らさずに 10 秒ほど録って測る（カートリッジの電源が入った状態で録ると、
試験のときと同じ雑音になる）。出すもの：
  サンプルレート、長さ、飽和の数
  直流（L・R）
  雑音の床（50ms 枠の RMS の中央値、L・R・和、dBFS）と、枠の最大 − 中央値（ポップの大きさ）
  雑音のスペクトルで目立つ線（ハムなど）：1 秒の Hann 窓の中央値のスペクトルで、まわり ±20Hz の中央値より
    LINE_DB 以上高い山を、大きい順に LINES 本
  L と R の相関係数（1 に近ければ、雑音の多くが両方に同じに乗っている：ハムや、モノラルの入力）
--chip を付けると、そのチップの対照の鳴る区間のうち、いちばん小さい区間が、いちばん大きい区間を −6dBFS に
合わせて録ったときに雑音の床から何 dB 上に来るかの目安を出す（compare.py は S/N 10dB 未満を判定しない）。
雑音の床は全帯域の値なので、音程のある区間（その音の周波数だけを見る）では、実際の S/N はこれより大きい。
"""
import argparse, csv, math, sys
from pathlib import Path
import numpy as np
import compare, notes
from targets import TARGETS

HERE = Path(__file__).resolve().parent
LINE_DB = 10.0
LINES = 8


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('wav')
    ap.add_argument('--chip')
    a = ap.parse_args()
    raw, rate = notes.read_wav(a.wav)
    print(f'{a.wav}: {rate} Hz、{len(raw) / rate:.1f} 秒、飽和 {int(np.sum(np.abs(raw) >= notes.CLIP))} サンプル')
    print(f'  直流 L {raw[:, 0].mean() * 32768:+.1f} R {raw[:, 1].mean() * 32768:+.1f}（16bit の値）')
    x = notes.highpass(raw, rate)
    n = notes.Noise(x, rate, int(0.5 * rate), len(x))   # 頭の 0.5 秒は、フィルタの立ち上がりを避けて捨てる
    blk = int(rate * notes.NOISE_BLOCK_MS / 1000)
    m = x[int(0.5 * rate):].sum(axis=1) / 2
    k = len(m) // blk
    bp = np.mean(m[:k * blk].reshape(k, blk) ** 2, axis=1)
    print(f'  雑音の床 L {notes.pdb(n.power(0)):.1f} R {notes.pdb(n.power(1)):.1f} 和 {notes.pdb(n.power()):.1f} dBFS'
          f'（{notes.NOISE_BLOCK_MS}ms 枠の中央値）、枠の最大 − 中央値 {notes.pdb(bp.max()) - notes.pdb(np.median(bp)):.1f} dB')
    L = min(rate, len(m))
    sp = n.spec(L)
    df = rate / (1 << int(math.ceil(math.log2(L * 4))))
    w = np.hanning(L)
    # 線（正弦波）の RMS。Noise.spec は雑音の RMS に合わせる補正を掛けているので外す
    rms = 2 * sp / notes.RAYLEIGH_RMS_PER_MEDIAN / np.sum(w) / math.sqrt(2)
    lv = 20 * np.log10(np.maximum(rms, 1e-12))
    half = int(20 / df)
    cand = []
    for i in range(int(20 / df), min(len(lv) - half, int(20000 / df))):
        if lv[i] == lv[i - 3:i + 4].max():
            base = np.median(lv[i - half:i + half])
            if lv[i] - base >= LINE_DB:
                cand.append((lv[i], i * df, lv[i] - base))
    cand.sort(reverse=True)
    lines = []
    for v, f, d in cand:
        # 強い線の近くの小さな山は、窓の漏れなので外す
        if any(abs(f - f2) <= 5 and v < v2 - 30 for v2, f2, _ in lines):
            continue
        lines.append((v, f, d))
    print(f'  目立つ線（±20Hz の中央値より {LINE_DB:.0f}dB 以上、RMS）：' +
          ('なし' if not lines else '、'.join(f'{f:.1f}Hz {v:.1f}dBFS(+{d:.0f})' for v, f, d in lines[:LINES])))
    c = np.corrcoef(x[int(0.5 * rate):, 0], x[int(0.5 * rate):, 1])[0, 1]
    print(f'  L と R の相関 {c:+.3f}')
    if a.chip:
        engines = TARGETS[a.chip][2]
        for e in engines:
            rows = list(csv.DictReader(open(HERE / 'control' / f'{e}_{a.chip}.csv', encoding='utf-8')))
            pk = [float(r['peak']) for r in rows if r['peak'] and not r['silent'] and not r['label'].startswith('lead')
                  and float(r['peak']) > -100]
            # compare.py と同じく、中ほどより QUIET_DB 以上小さい区間は「鳴らない」区間として除く
            mid = float(np.median(pk))
            pk = [p for p in pk if p > mid - compare.QUIET_DB]
            top, low = max(pk), min(pk)
            print(f'  {e}: 区間の peak は最大 {top:.1f}、最小 {low:.1f} dBFS（差 {top - low:.1f} dB）。'
                  f'いちばん大きい区間を録音で −6dBFS に合わせると、いちばん小さい区間は雑音の床の '
                  f'{(-6 - (top - low)) - notes.pdb(n.power()):.1f} dB 上')


if __name__ == '__main__':
    main()
