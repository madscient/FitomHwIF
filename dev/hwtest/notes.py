"""FMEngineTest でパッチを鳴らした WAV を、パッチの時刻表に沿って区間ごとに測る。

    py notes.py PATCH.json WAV [WAV ...] [--ref REF.wav | --align] [--csv OUT.csv]

区間は、パッチのチャンネルごとの key_on から note_ms（発音）と、続く rest_ms（余韻）。

位置の合わせ方：
  指定なし  時刻表どおりに切る（オフライン描画の WAV だけに使える）
  --ref     対照（WAV か control/*.env.json）と音量の包絡の相互相関が最大になる所に全体を合わせ、区間ごとに
            見込みの位置の ±100ms で立ち上がりを探し直す。実機の録音にも対照自身にも、これを使う
            （同じ測り方にして、測り方の癖を両方に同じだけ乗せる）。同じ形の音が等間隔に並ぶパッチ（OPM）では、
            1 区間ずれた所の相関が最大と 2〜3% しか違わず、ずれた方が勝つことがある。区間ごとの大きさの比が対照と
            違ったり、大きい区間が鳴らなかったりすると、1〜2 区間ずれた所の相関が最大になる。そこで、最大から
            LAG_TIE の内の山と、最大の山から区間の間隔の整数倍だけ前後にずらした位置を候補にして、注記の音程が
            見える区間の多い方、それも同じなら区間ごとに「鳴っているか」が対照と一致する数の多い方を選ぶ。
            選んだ位置で注記の音程が見えた区間の数を出し、半分に足りなければ位置合わせを疑うよう書く
  --align   --ref の代わりに、録音の最初の発音で全体を合わせる。最初の音が鳴らないと全体がずれる

リアルタイム再生は区間ごとに眠るので、誤差が積もる。区間の位置は、前の区間で見つけた位置から
時刻表の間隔だけ進めた所を見込みにする。立ち上がりが CHAIN_MIN_DB に届かない区間（鳴らない音）は、
見つけた位置を次の区間の起点にしない。

録音機に由来するものへの備え：
  - 測る前に全体へ HP_HZ の高域通過（1 次の直流除去を 2 回、因果的）を掛ける。直流と、ゆっくりした揺れを除く。
    エンジンの中にも直流を出すものがある（YMFM の OPNA で約 −31dBFS）ので、対照にも同じものを掛ける
  - 雑音の床は、最初の音（頭の空きの区間の次）より前の部分から取る。録音では、再生の前に 1 秒以上の空白を
    置く。電源を入れたときのポップなどに引っ張られないよう、50ms の枠の中央値で取る。スペクトルも、
    区間と同じ長さの枠の中央値で取る（ハムの線が残る）
  - 音量は、雑音の電力を差し引いた値も出す（*_nc）。S/N が小さい値は、比べる側で「判定できない」とする

測る値（区間ごと）：
  t_on_ms  見つけた発音の位置（ms）
  silent   発音の間の 10ms 枠の RMS がどれも -120dBFS 未満なら 1
  peak     発音の間の 10ms 枠の RMS の最大（dBFS、L と R の平均）
  peak_nc  peak から雑音の床の電力を差し引いた値（dBFS）。床以下なら空
  peak_snr peak − 雑音の床（dB）
  rms      発音の中ほど（頭 100ms と尻 50ms を除く）の RMS（dBFS、L と R の平均）
  rms_nc   rms から雑音の床の電力を差し引いた値。床以下なら空
  snr      rms − 雑音の床（dB）
  L, R     発音の中ほどの L・R 別の RMS（dBFS）
  snr_L, snr_R  L・R 別の、それぞれの雑音の床に対する dB
  pan      R − L（dB）。+ は右寄り
  pan_head, snr_hL, snr_hR  発音の頭 HEAD_MS の R − L と、L・R 別の S/N。打楽器の定位はこれで比べる
  fpk      発音の中ほどを Hann 窓で FFT し、40-4000Hz で最大のピーク（放物線で補間）
  f0       fpk の 1/2〜1/5 の位置に、fpk − 30dB 以上で、雑音のスペクトルより SUB_OVER_NOISE_DB 以上高いピークが
           あれば、その最も低いもの。無ければ fpk
  f0_snr   f0 のピークの、雑音のスペクトル（f0 の ±1% の最大）に対する dB
  fexp     注記（_comment）に書いてある周波数（"262Hz" などの数）
  fnear    fexp の ±6% で最大のピーク。前の音の余韻が残る区間では fpk が前の音を拾うので、こちらを見る
  near_db  fnear のピークの、fpk のピークに対する dB
  fnear_snr fnear のピークの、雑音のスペクトルに対する dB
  fnear_lvl fnear のピークの振幅（同じ振幅の正弦波の dBFS）。その音の周波数だけを見るので、前の音の余韻が
           重なる区間でも、その音の大きさを取れる
  pan_near fnear の周波数のピークの R − L（dB）。前の音の余韻やハムが反対側にあっても動かない
  snr_nL, snr_nR  同じピークの L・R 別の S/N（雑音は L と R で相関が無いとみなし、和の雑音のスペクトルの √2 倍）
  h2..h5   f0 の 2〜5 倍の位置（±3%）のピークの、f0 のピークに対する dB。アナログ段の帯域で変わる
  attack   区間の頭から、10ms 枠の RMS が peak − 3dB に届くまで（ms）
  rel20    key_off から、key_off 直前の 10ms 枠より 20dB 下がるまで（ms）。rest の中で下がらなければ空。
           雑音の床から 26dB 上に届かない区間は、20dB 下がるのを見られないので空
  clip     区間（発音と余韻）の中で、絶対値が CLIP 以上のサンプルの数。録音の飽和
全体の値（各行に同じものを書く）：floor・floor_L・floor_R（雑音の床、dBFS）、floor_ms（床を取った長さ）
打楽器・雑音の音色では fpk・f0・h2..h5 に意味が無い。比べるのは peak・pan だけにする。
"""
import argparse, csv, json, math, re, sys, wave
from pathlib import Path
import numpy as np

FRAME_MS = 10
RISE_FRAME_MS = 5
RISE_BACK_MS = 20
RISE_SEARCH_MS = 100
RISE_MIN_DB = 3.0
CHAIN_MIN_DB = 10.0
LAG_TIE = 0.05
# 同点の選び直しで「鳴っている」とみなす、包絡の最大からの dB。録音の最大は SPON のポップに引かれないよう
# 上位 SOUNDING_PCT の分位で取る（ポップは数枠、音は 1 区間で数十枠ある）
SOUNDING_DB = 40.0
SOUNDING_PCT = 98
# 位置の選び直しで「注記の音程が見える」とみなす幅と、最大のピークからの dB。前提：パッチの区間を k ずらしたとき、
# 注記が 3% の内で一致する区間が少ないこと（patches/ の全部で、最大は opna.json を 5 区間ずらしたときの 2 つ）。
# 正しい位置で 3 つ以上の区間の音程が見えれば、ずれた位置に負けない
PITCH_TOL = 0.03
PITCH_WITHIN_DB = 6.0
SILENT = 1e-6
HP_HZ = 10.0
NOISE_BLOCK_MS = 50
NOISE_MAX_MS = 3000
CLIP = 0.999
SUB_OVER_NOISE_DB = 10.0
HEAD_MS = 100
# Rayleigh 分布の RMS / 中央値。雑音のスペクトルの中央値から RMS の大きさを見積もる
RAYLEIGH_RMS_PER_MEDIAN = 1.201


def read_wav(path):
    with wave.open(str(path), 'rb') as w:
        ch, width, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 2:
        x = np.frombuffer(raw, '<i2').astype(np.float64) / 32768.0
    elif width == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        x = np.where(v >= 1 << 23, v - (1 << 24), v).astype(np.float64) / float(1 << 23)
    elif width == 4:
        x = np.frombuffer(raw, '<i4').astype(np.float64) / float(1 << 31)
    else:
        sys.exit(f'{path}: {width * 8}bit の WAV は読めない')
    x = x.reshape(-1, ch)
    if ch == 1:
        x = np.repeat(x, 2, axis=1)
    return x[:, :2], rate


def highpass(x, rate, fc=HP_HZ):
    """1 次の直流除去（H(z) = (1 − z⁻¹)/(1 − R z⁻¹)）を 2 回掛ける。因果的なフィルタにしてある。
    位相を変えないフィルタは発音の数十 ms 前から小さな応答を出し、無音の頭の後ろでは、それを立ち上がりと
    取り違えるため。インパルス応答を時定数の 20 倍で切り、FFT で畳み込む。
    頭を最初の値で 1 秒延ばしてから掛ける。最初のサンプルから直流が乗っていると、その段差に応答が出るため。"""
    R = 1 - 2 * math.pi * fc / rate
    K = int(20 / (1 - R))
    h1 = np.empty(K)
    h1[0] = 1.0
    h1[1:] = (R - 1) * R ** np.arange(K - 1)
    h = np.convolve(h1, h1)
    pad = int(rate)
    y = np.concatenate([np.repeat(x[:1], pad, axis=0), x])
    n = len(y) + len(h) - 1
    nfft = 1 << int(math.ceil(math.log2(n)))
    H = np.fft.rfft(h, nfft)
    out = np.stack([np.fft.irfft(np.fft.rfft(y[:, c], nfft) * H, nfft)[:len(y)] for c in range(y.shape[1])], axis=1)
    return out[pad:]


def schedule(patch):
    """FMEngineTest の playPatches と同じ順に、区間の時刻表を作る。"""
    j = json.loads(Path(patch).read_text(encoding='utf-8'))
    g = j.get('global', {})
    gn, gr = g.get('note_ms', 800), g.get('rest_ms', 200)
    t = 0
    out = []
    for chip, c in j['chips'].items():
        for ch in c.get('channels', []):
            n, r = ch.get('note_ms', gn), ch.get('rest_ms', gr)
            out.append(dict(chip=chip, ch=ch.get('ch', 0), label=ch.get('_comment', ''),
                            t_on=t, note=n, rest=r))
            t += n + r
    return out


def db(v):
    return 20 * math.log10(v) if v > 1e-12 else -240.0


def pdb(p):
    return 10 * math.log10(p) if p > 1e-24 else -240.0


def frames_rms(m, rate, a, b, frame_ms=FRAME_MS):
    f = int(rate * frame_ms / 1000)
    a = max(a, 0)
    b = min(b, len(m))
    n = (b - a) // f
    if n <= 0:
        return np.zeros(0)
    seg = m[a:a + n * f].reshape(n, f)
    return np.sqrt(np.mean(seg ** 2, axis=1))


def spectrum(x, rate):
    w = np.hanning(len(x))
    nfft = 1 << int(math.ceil(math.log2(len(x) * 4)))
    s = np.abs(np.fft.rfft(x * w, nfft))
    return s, rate / nfft


def peak_near(s, df, f, tol):
    lo, hi = int(f * (1 - tol) / df), min(int(f * (1 + tol) / df) + 1, len(s))
    if hi <= lo or lo < 0:
        return 0.0
    return float(np.max(s[lo:hi]))


def interp_peak(s, df, lo, hi):
    lo, hi = max(lo, 1), min(hi, len(s) - 1)
    k = lo + int(np.argmax(s[lo:hi]))
    a, b, c = s[k - 1], s[k], s[k + 1]
    den = a - 2 * b + c
    return (k + (0.5 * (a - c) / den if den else 0.0)) * df, float(b)


class Noise:
    """雑音の床。区間より前の部分から、ポップに引っ張られないよう中央値で取る。"""

    def __init__(self, x, rate, a, b):
        self.x = x[max(a, 0):max(b, 0)]
        self.rate = rate
        self.ms = len(self.x) / rate * 1000
        blk = int(rate * NOISE_BLOCK_MS / 1000)
        self.p = []
        for c in (0, 1, None):
            m = self.x.sum(axis=1) / 2 if c is None else self.x[:, c]
            n = len(m) // blk
            self.p.append(float(np.median(np.mean(m[:n * blk].reshape(n, blk) ** 2, axis=1))) if n else 0.0)
        self._spec = {}

    def power(self, c=None):
        return self.p[2] if c is None else self.p[c]

    def spec(self, n):
        """長さ n の Hann 窓で見た雑音のスペクトル（区間の spectrum と同じ大きさの尺度）。
        雑音の部分が n より短いときは、白色雑音として長さの比の平方根で引き伸ばす。"""
        if n in self._spec:
            return self._spec[n]
        m = self.x.sum(axis=1) / 2
        nfft = 1 << int(math.ceil(math.log2(n * 4)))
        L = min(n, len(m))
        if L < 64:
            self._spec[n] = None
            return None
        segs = [m[i:i + L] for i in range(0, len(m) - L + 1, max(L // 2, 1))]
        w = np.hanning(L)
        mags = np.array([np.abs(np.fft.rfft(s * w, nfft)) for s in segs])
        s = np.median(mags, axis=0) * RAYLEIGH_RMS_PER_MEDIAN * math.sqrt(n / L)
        self._spec[n] = s
        return s


def find_onset(m, rate, a, b, thresh):
    r = frames_rms(m, rate, a, b)
    idx = np.nonzero(r > thresh)[0]
    if len(idx) == 0:
        return None
    return a + idx[0] * int(rate * FRAME_MS / 1000)


def rise_onset(x, rate, center):
    """L・R・和のうち、最も大きく立ち上がったものの (位置, 上がった dB)。
    左だけの余韻の上に右だけの音が鳴る区間では、和では立ち上がりが埋もれるため。"""
    best = None
    for m in (x[:, 0], x[:, 1], x.sum(axis=1) / 2):
        r = rise_onset_1(m, rate, center)
        if r is not None and (best is None or r[1] > best[1]):
            best = r
    return best


def rise_onset_1(m, rate, center):
    """center の ±RISE_SEARCH_MS で、RISE_BACK_MS 前の枠より最も大きく上がった枠から上がり始めまで
    遡った位置と、上がった dB。RISE_MIN_DB に届かなければ None。前の音の余韻が残る区間でも
    発音を拾うため、レベルの閾値ではなく立ち上がりで探す。"""
    f = int(rate * RISE_FRAME_MS / 1000)
    back = RISE_BACK_MS // RISE_FRAME_MS
    a0 = max(center - int(rate * RISE_SEARCH_MS / 1000) - back * f, 0)
    b = center + int(rate * RISE_SEARCH_MS / 1000)
    r = frames_rms(m, rate, a0, b, RISE_FRAME_MS)
    if len(r) <= back:
        return None
    lv = 20 * np.log10(np.maximum(r, 1e-7))
    d = lv[back:] - lv[:-back]
    k = int(np.argmax(d))
    if d[k] < RISE_MIN_DB:
        return None
    j = k + back
    while j > 0 and lv[j - 1] < lv[j] - 0.5:
        j -= 1
    return fine_onset(m, rate, a0 + j * f), float(d[k])


def fine_onset(m, rate, coarse):
    """粗い位置の前後を 1ms 枠で見直し、直前の水準（coarse の 25〜10ms 前の中央値）より 6dB 上がった
    最初の枠の頭に詰める。5ms 枠の境目の位置で 1〜3 枠ずれるのを除くため。"""
    f = int(rate / 1000)
    a = max(coarse - 25 * f, 0)
    r = frames_rms(m, rate, a, coarse + 20 * f, 1)
    if len(r) < 30:
        return coarse
    lv = 20 * np.log10(np.maximum(r, 1e-7))
    base = np.median(lv[:15])
    idx = np.nonzero(lv[15:] > base + 6)[0]
    return a + (15 + int(idx[0])) * f if len(idx) else coarse


def envelope_db(m, rate):
    """FRAME_MS 枠の RMS（dBFS）。対照の包絡として JSON に残すのもこれ（高域通過を掛けた後の信号から取る）。"""
    r = frames_rms(m, rate, 0, len(m))
    return 20 * np.log10(np.maximum(r, 1e-7))


def load_ref(path):
    """対照を WAV か、write_envelope で書いた包絡の JSON から読み、包絡を返す。"""
    if str(path).endswith('.json'):
        j = json.loads(Path(path).read_text(encoding='utf-8'))
        if j.get('frame_ms') != FRAME_MS or j.get('highpass_hz') != HP_HZ:
            sys.exit(f'{path}: frame_ms {FRAME_MS}・highpass_hz {HP_HZ} で作ったものでない。control.py で作り直す')
        return np.array(j['env_db'], dtype=np.float64)
    x, rate = read_wav(path)
    return envelope_db(highpass(x, rate).sum(axis=1) / 2, rate)


def write_envelope(wav, path):
    x, rate = read_wav(wav)
    env = envelope_db(highpass(x, rate).sum(axis=1) / 2, rate)
    Path(path).write_text(json.dumps({'frame_ms': FRAME_MS, 'highpass_hz': HP_HZ, 'source': Path(wav).name,
                                      'env_db': [round(float(v), 1) for v in env]}) + '\n',
                          encoding='utf-8', newline='\n')


def ref_corr(m, ref_env, rate, max_lag_ms=60000):
    """録音の包絡と対照の包絡の相互相関。(遅れ〔FRAME_MS 枠〕の配列, 値の配列)（録音が遅い側を正）。
    包絡は最大 − 50dB で切って、雑音の床の違いを消す。"""
    a = envelope_db(m, rate)
    b = ref_env
    a = np.maximum(a, a.max() - 50)
    b = np.maximum(b, b.max() - 50)
    a = a - a.mean()
    b = b - b.mean()
    nfft = 1 << int(math.ceil(math.log2(len(a) + len(b))))
    c = np.fft.irfft(np.fft.rfft(a, nfft) * np.conj(np.fft.rfft(b, nfft)), nfft)
    # 循環相関の添字 k は、len(a) 未満なら遅れ k、それ以外は k − nfft（負の遅れ）。nfft は len(a) + len(b) 以上
    # なので折り返しは重ならない
    k = np.arange(nfft)
    lags = np.where(k < len(a), k, k - nfft)
    ok = np.abs(lags) <= max_lag_ms // FRAME_MS
    return lags[ok], c[ok]


def ref_lag_candidates(m, ref_env, rate, max_lag_ms=60000, corr=None):
    """相互相関の山を、高い順に [(遅れ ms, 値)] で返す。最大と、最大から LAG_TIE の内に並んだ山（互いに 300ms 以上
    離れたもの）。最初の音が鳴らなくても、全体の形で合わせられる。corr は ref_corr の結果（渡せば計算し直さない）"""
    lags, vals = corr if corr is not None else ref_corr(m, ref_env, rate, max_lag_ms)
    order = np.argsort(vals)[::-1]
    top = float(vals[order[0]])
    out = []
    for i in order:
        if out and (top <= 0 or vals[i] < top * (1 - LAG_TIE)):
            break
        lag = int(lags[i]) * FRAME_MS
        if all(abs(lag - o[0]) > 300 for o in out):
            out.append((lag, float(vals[i])))
    return out


def sounding(env, t0_ms, t1_ms, thr):
    w = env[max(int(t0_ms // FRAME_MS), 0):max(int(math.ceil(t1_ms / FRAME_MS)), 0)]
    return len(w) > 0 and float(w.max()) >= thr


def expected_hz(label):
    """注記の「◯Hz」の数。無ければ None"""
    mm = re.search(r'([0-9]+(?:\.[0-9]+)?)\s*Hz', label)
    return float(mm.group(1)) if mm else None


def pitched(s):
    """音程を比べられる区間の注記の周波数。頭の空きと打楽器（「~」付き）は None"""
    if s['label'].startswith('lead') or '~' in s['label']:
        return None
    return expected_hz(s['label'])


def pitch_hits(m, rate, sched, lag):
    """lag で合わせたとき、注記に周波数のある区間のうち、発音の中ほどで注記の ±PITCH_TOL のピークが
    40〜4000Hz の最大のピークから PITCH_WITHIN_DB の内にある数"""
    n = 0
    for s in sched:
        fe = pitched(s)
        if fe is None:
            continue
        a = int((s['t_on'] + lag + 100) * rate / 1000)
        b = int((s['t_on'] + lag + s['note'] - 50) * rate / 1000)
        if a < 0 or b > len(m) or b - a < int(0.1 * rate):
            continue
        sp, df = spectrum(m[a:b], rate)
        _, ppk = interp_peak(sp, df, int(40 / df), int(4000 / df))
        n += ppk > 0 and peak_near(sp, df, fe, PITCH_TOL) >= ppk * 10 ** (-PITCH_WITHIN_DB / 20)
    return n


def ref_lag_ms(m, ref_env, rate, sched):
    """全体の位置（ms）。候補は、相互相関の山のうち最大から LAG_TIE の内のものと、最大の山から区間の間隔の整数倍
    （区間の数 − 1 倍まで）だけ前後にずらした位置。候補が 2 つ以上なら、注記の音程が見える区間の多い候補を選ぶ。
    同じなら、音のある区間ごとに録音と対照の「鳴っているか」が一致する数の多い候補、それも同じなら相関の高い方。
    ずらした位置を足すのは、正しい位置の相関が LAG_TIE の内に入らないことがあるため。1 つの区間が他より大きい
    パッチでその区間が鳴らないと 1 区間ずれた所が最大になり（録音機の模型の OPL4AWM）、区間ごとの大きさの比が
    対照と違うと 2 区間ずれた所が最大になった（塔の OPNB の実機の録音。SSG が FM に比べて対照より小さい）。
    音程を一致の数より先に見るのは、ずらした位置の方が「鳴っている」区間が多くなることがあるため。最初の区間が
    鳴らない録音（電源の直後の書き込みが効かない FM-PAC）では、1 区間後ろにずらすと全区間が「鳴っている」になる。
    また、録音の雑音の床が最大の音から SOUNDING_DB 以内にあると、全区間が「鳴っている」になって一致の数で
    分けられない（録音機の模型の OPNB）"""
    lags, vals = ref_corr(m, ref_env, rate)
    cands = ref_lag_candidates(m, ref_env, rate, corr=(lags, vals))
    secs_on = [s['t_on'] for s in sched if not s['label'].startswith('lead')]
    top = cands[0][0]
    for d in sorted({b - a for a, b in zip(secs_on, secs_on[1:]) if b > a}):
        for k in range(1, len(secs_on)):
            for lag in (top - k * d, top + k * d):
                hit = np.nonzero(lags == lag // FRAME_MS)[0]
                if len(hit) and all(abs(lag - c[0]) > 300 for c in cands):
                    cands.append((lag, float(vals[hit[0]])))
    if len(cands) == 1:
        return cands[0][0]
    a = envelope_db(m, rate)
    ta = float(np.percentile(a, SOUNDING_PCT)) - SOUNDING_DB
    tb = float(ref_env.max()) - SOUNDING_DB
    secs = [s for s in sched if not s['label'].startswith('lead')]

    def agree(lag):
        return sum(sounding(a, s['t_on'] + lag, s['t_on'] + lag + s['note'], ta) ==
                   sounding(ref_env, s['t_on'], s['t_on'] + s['note'], tb) for s in secs)
    return max(cands, key=lambda cv: (pitch_hits(m, rate, sched, cv[0]), agree(cv[0]), cv[1]))[0]


def locate(x, rate, sched, align, ref, first_on=None):
    """区間ごとの発音の位置（サンプル）と、全体の位置（ms）。
    first_on は align のときだけ使う、頭の空きを除いた最初の区間の発音の位置（サンプル）。録音の最初の音が区間ではない
    とき（実機の電源を入れた音など）に、呼ぶ側が別の手がかりで見つけて渡す。"""
    m = x.sum(axis=1) / 2
    ms = rate / 1000
    shift = 0
    if ref is not None:
        shift = int(ref_lag_ms(m, ref, rate, sched) * ms)
    elif align and first_on is not None:
        k = next(i for i, s in enumerate(sched) if not s['label'].startswith('lead'))
        shift = first_on - int(sched[k]['t_on'] * ms)
    elif align:
        allr = frames_rms(m, rate, 0, len(m))
        floor = np.percentile(allr, 5)
        thr = max(allr.max() * 10 ** (-40 / 20), floor * 10 ** (10 / 20), 1e-6)
        shift = (find_onset(m, rate, 0, len(m), thr) or 0) - int(sched[0]['t_on'] * ms)
    ons, prev_on = [], None
    for i, s in enumerate(sched):
        on = int(s['t_on'] * ms) + shift
        expected, found = on, None
        if align or ref is not None:
            if i > 0:
                on = expected = prev_on + int((s['t_on'] - sched[i - 1]['t_on']) * ms)
            # 頭の空きの区間は無音と決まっているので探し直さない（エンジンが起動の直後に出す音を拾うため）
            if (i > 0 or ref is not None) and not s['label'].startswith('lead'):
                o = rise_onset(x, rate, on)
                if o is not None:
                    on, found = o
        prev_on = on if found is None or found >= CHAIN_MIN_DB else expected
        ons.append(on)
    return ons, shift / ms


def measure(x, rate, sched, align, ref=None, first_on=None):
    x = highpass(x, rate)
    m = x.sum(axis=1) / 2
    ms = rate / 1000
    ons, shift = locate(x, rate, sched, align, ref, first_on)
    first = next((on for on, s in zip(ons, sched) if not s['label'].startswith('lead')), ons[0])
    nb = first - int(20 * ms)
    noise = Noise(x, rate, max(nb - int(NOISE_MAX_MS * ms), 0), nb)
    pf = noise.power()
    glob = dict(floor=round(pdb(pf), 1), floor_L=round(pdb(noise.power(0)), 1),
                floor_R=round(pdb(noise.power(1)), 1), floor_ms=int(noise.ms))
    rows = []
    for on, s in zip(ons, sched):
        off = on + int(s['note'] * ms)
        end = off + int(s['rest'] * ms)
        row = dict(chip=s['chip'], ch=s['ch'], label=s['label'], t_on_ms=round(on / ms, 1), **glob)
        row['clip'] = int(np.sum(np.abs(x[max(on, 0):end]) >= CLIP))
        fr = frames_rms(m, rate, on, off)
        if len(fr) == 0 or fr.max() < SILENT:
            row.update(peak=round(db(fr.max() if len(fr) else 0), 1), silent=1)
            rows.append(row)
            continue
        pk = fr.max()
        row['peak'] = round(db(pk), 1)
        row['peak_snr'] = round(pdb(pk ** 2) - pdb(pf), 1)
        if pk ** 2 > pf:
            row['peak_nc'] = round(pdb(pk ** 2 - pf), 1)
        a3 = np.nonzero(fr > pk * 10 ** (-3 / 20))[0]
        row['attack'] = int(a3[0] * FRAME_MS)
        a, b = on + int(100 * ms), off - int(50 * ms)
        if b - a < int(100 * ms):
            a, b = on, off
        seg = m[a:b]
        p = float(np.mean(seg ** 2))
        row['rms'] = round(pdb(p), 1)
        row['snr'] = round(pdb(p) - pdb(pf), 1)
        if p > pf:
            row['rms_nc'] = round(pdb(p - pf), 1)
        pl = float(np.mean(x[a:b, 0] ** 2))
        pr = float(np.mean(x[a:b, 1] ** 2))
        row['L'], row['R'], row['pan'] = round(pdb(pl), 1), round(pdb(pr), 1), round(pdb(pr) - pdb(pl), 1)
        row['snr_L'] = round(pdb(pl) - pdb(noise.power(0)), 1)
        row['snr_R'] = round(pdb(pr) - pdb(noise.power(1)), 1)
        # 頭の HEAD_MS の L・R。打楽器は中ほどではもう消えているので、定位はここで取る
        h1 = on + int(HEAD_MS * ms)
        hl, hr = float(np.mean(x[on:h1, 0] ** 2)), float(np.mean(x[on:h1, 1] ** 2))
        row['pan_head'] = round(pdb(hr) - pdb(hl), 1)
        row['snr_hL'] = round(pdb(hl) - pdb(noise.power(0)), 1)
        row['snr_hR'] = round(pdb(hr) - pdb(noise.power(1)), 1)
        sp, df = spectrum(seg, rate)
        win_sum = float(np.sum(np.hanning(len(seg))))
        ns = noise.spec(len(seg))

        def snr_at(f, mag):
            if ns is None:
                return ''
            return round(db(mag) - db(peak_near(ns, df, f, 0.01)), 1)

        fpk, ppk = interp_peak(sp, df, int(40 / df), int(4000 / df))
        f0, p0 = fpk, ppk
        for d in (5, 4, 3, 2):
            fd = fpk / d
            pd = peak_near(sp, df, fd, 0.01)
            # 下の山は、雑音のスペクトルより SUB_OVER_NOISE_DB 以上高いときだけ採る。録音のハムや低域の雑音の山を
            # 基本波と取り違えないため
            if fd >= 40 and pd > ppk * 10 ** (-30 / 20) and \
                    (ns is None or pd > peak_near(ns, df, fd, 0.01) * 10 ** (SUB_OVER_NOISE_DB / 20)):
                w = int(0.01 * fd / df) + 1
                f0, p0 = interp_peak(sp, df, int(round(fd / df)) - w, int(round(fd / df)) + w + 1)
                break
        row['fpk'], row['f0'], row['f0_snr'] = round(fpk, 2), round(f0, 2), snr_at(f0, p0)
        fe = expected_hz(s['label'])
        if fe is not None:
            fn, pn = interp_peak(sp, df, int(fe * 0.94 / df), int(fe * 1.06 / df) + 1)
            row['fexp'], row['fnear'], row['near_db'] = fe, round(fn, 2), round(db(pn) - db(ppk), 1)
            row['fnear_snr'] = snr_at(fn, pn)
            row['fnear_lvl'] = round(db(2 * pn / win_sum), 1)
            # L・R 別の、その音の周波数のピーク。雑音は L と R で相関が無いとみなし、和の雑音の √2 倍とする
            pl_ = peak_near(spectrum(x[a:b, 0], rate)[0], df, fn, 0.005)
            pr_ = peak_near(spectrum(x[a:b, 1], rate)[0], df, fn, 0.005)
            row['pan_near'] = round(db(pr_) - db(pl_), 1)
            if ns is not None:
                nn = peak_near(ns, df, fn, 0.01) * math.sqrt(2)
                row['snr_nL'], row['snr_nR'] = round(db(pl_) - db(nn), 1), round(db(pr_) - db(nn), 1)
        for h in range(2, 6):
            row[f'h{h}'] = round(db(peak_near(sp, df, f0 * h, 0.03)) - db(p0), 1)
        last = frames_rms(m, rate, off - int(rate * FRAME_MS / 1000), off)
        tail = frames_rms(m, rate, off, end)
        if len(last) and last[0] > SILENT and pdb(last[0] ** 2) - pdb(pf) >= 26:
            idx = np.nonzero(tail < last[0] * 0.1)[0]
            row['rel20'] = int(idx[0] * FRAME_MS) if len(idx) else ''
        rows.append(row)
    return rows, shift


COLS = ['file', 'chip', 'ch', 'label', 't_on_ms', 'silent', 'clip', 'peak', 'peak_nc', 'peak_snr',
        'rms', 'rms_nc', 'snr', 'L', 'R', 'snr_L', 'snr_R', 'pan', 'pan_head', 'snr_hL', 'snr_hR',
        'fpk', 'f0', 'f0_snr', 'fexp', 'fnear', 'near_db', 'fnear_snr', 'fnear_lvl', 'pan_near', 'snr_nL', 'snr_nR', 'h2', 'h3', 'h4', 'h5', 'attack', 'rel20',
        'floor', 'floor_L', 'floor_R', 'floor_ms']


def write_csv(path, rows):
    f = open(path, 'w', newline='', encoding='utf-8') if path else sys.stdout
    wr = csv.DictWriter(f, COLS, lineterminator='\n')
    wr.writeheader()
    for r in rows:
        wr.writerow({k: r.get(k, '') for k in COLS})
    if path:
        f.close()


def main():
    ap = argparse.ArgumentParser(description='FMEngineTest のパッチを鳴らした WAV を区間ごとに測る')
    ap.add_argument('patch')
    ap.add_argument('wavs', nargs='+')
    ap.add_argument('--ref', help='対照の WAV か、包絡の JSON（control/*.env.json）。録音の位置をこれに合わせる')
    ap.add_argument('--align', action='store_true', help='録音の最初の発音で位置を合わせる')
    ap.add_argument('--csv', help='書き出す CSV。省略すると標準出力')
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    sys.stderr.reconfigure(encoding='utf-8')
    sched = schedule(a.patch)
    ref = load_ref(a.ref) if a.ref else None
    out = []
    for w in a.wavs:
        x, rate = read_wav(w)
        rows, shift = measure(x, rate, sched, a.align, ref)
        if ref is not None or a.align:
            fl = rows[0]
            n_p = sum(pitched(s) is not None for s in sched)
            hits = pitch_hits(highpass(x, rate).sum(axis=1) / 2, rate, sched, shift)
            print(f'# {w}: 全体の位置 {shift:+.1f} ms、雑音の床 {fl["floor"]} dBFS（{fl["floor_ms"]} ms から）、'
                  f'注記の音程が見えた区間 {hits}/{n_p}', file=sys.stderr)
            if fl['floor_ms'] < 1000:
                print(f'# {w}: 雑音の床を取れた長さが 1 秒に足りない。再生の前に空白を置いて録る', file=sys.stderr)
            if hits * 2 < n_p:
                print(f'# {w}: 注記の音程が見えた区間が半分に足りない。鳴っていないか、位置がずれている。'
                      f'区間ごとの f0・fnear を前後の区間の fexp と見比べる', file=sys.stderr)
        for r in rows:
            r['file'] = Path(w).stem
        out += rows
    write_csv(a.csv, out)


if __name__ == '__main__':
    main()
