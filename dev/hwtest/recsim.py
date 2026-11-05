"""録音機の模型。対照の WAV から、実機をリアルタイム再生して録ったような WAV を作る（判定の確かめ用）。

足すもの（Recorder の欄。既定値は、ライン入力の一般的な録音機を想定した推測の値で、測った値ではない）：
  preroll_s    再生の前の空白（秒）。雑音の床はここから取る
  pop_db       空白の中の 1 か所に入れる 2ms のポップ（スロットの電源を入れたときなどを想定）
  jitter_ms    区間ごとに尻を 0〜この ms 削る。リアルタイム再生の眠りの誤差を、前の音の余韻から次の音が
               立ち上がる形のまま積む
  crosstalk_db L と R の漏れ
  lp_hz        アナログ段の 1 次の低域通過
  gain_db      録音の利得
  wander_db, wander_hz  利得のゆっくりしたふらつき（正弦波）
  ppm          録音機のサンプルのクロックのずれ（正で、録音した音の高さが下がる）
  out_rate     録音のサンプルレート
  dc           直流
  white_db     白色雑音（dBFS RMS）
  hum_db       50Hz のハム（dBFS RMS）。2・3 倍を 8dB・13dB 下で足す
16bit に丸め、±1 で切る。
"""
import math
from dataclasses import dataclass
import numpy as np


@dataclass
class Recorder:
    preroll_s: float = 1.5
    pop_db: float = -20.0
    jitter_ms: float = 12.0
    crosstalk_db: float = -50.0
    lp_hz: float = 15000.0
    gain_db: float = -12.0
    wander_db: float = 0.5
    wander_hz: float = 0.1
    ppm: float = 150.0
    out_rate: int = 48000
    dc: float = 0.003
    white_db: float = -80.0
    hum_db: float = -62.0


def record(x, rate, sched, rec, seed):
    """x（対照、rate）を rec で録った WAV と、区間ごとの正しい発音の位置（ms、録音の時間で）。"""
    rng = np.random.default_rng(seed)
    ms = rate / 1000
    parts, truth, pos = [], [], 0
    for i, s in enumerate(sched):
        a = int(s['t_on'] * ms)
        b = int((s['t_on'] + s['note'] + s['rest']) * ms) if i + 1 < len(sched) else len(x)
        if i + 1 < len(sched):
            b -= int(rng.uniform(0, rec.jitter_ms) * ms)
        truth.append(pos / ms)
        parts.append(x[a:b])
        pos += b - a
    y = np.concatenate(parts)
    k = 10 ** (rec.crosstalk_db / 20)
    y = np.stack([y[:, 0] + k * y[:, 1], y[:, 1] + k * y[:, 0]], axis=1)
    n = len(y)
    nfft = 1 << int(math.ceil(math.log2(n)))
    f = np.fft.rfftfreq(nfft, 1 / rate)
    H = 1 / (1 + 1j * f / rec.lp_hz)
    y = np.stack([np.fft.irfft(np.fft.rfft(y[:, c], nfft) * H, nfft)[:n] for c in (0, 1)], axis=1)
    pre = int(rec.preroll_s * rate)
    y = np.concatenate([np.zeros((pre, 2)), y, np.zeros((int(0.5 * rate), 2))])
    truth = [t + rec.preroll_s * 1000 for t in truth]
    t = np.arange(len(y)) / rate
    g = 10 ** ((rec.gain_db + rec.wander_db * np.sin(2 * math.pi * rec.wander_hz * t + rng.uniform(0, 2 * math.pi))) / 20)
    y = y * g[:, None]
    # 録音機のクロックが ppm だけ速いと、実時間の 1 秒に out_rate × (1 + ppm) 個のサンプルを取る
    step = rate / (rec.out_rate * (1 + rec.ppm * 1e-6))
    ti = np.arange(int((len(y) - 1) / step)) * step
    y = np.stack([np.interp(ti, np.arange(len(y)), y[:, c]) for c in (0, 1)], axis=1)
    truth = [v * (1 + rec.ppm * 1e-6) for v in truth]
    r = rec.out_rate
    tt = np.arange(len(y)) / r
    hum = sum(10 ** ((rec.hum_db - d) / 20) * math.sqrt(2) * np.sin(2 * math.pi * 50 * h * tt + rng.uniform(0, 6.3))
              for h, d in ((1, 0), (2, 8), (3, 13)))
    y = y + hum[:, None] + rec.dc + rng.normal(0, 10 ** (rec.white_db / 20), y.shape)
    p = int(rng.uniform(0.2, 0.8) * rec.preroll_s * r)
    y[p:p + int(0.002 * r)] += 10 ** (rec.pop_db / 20)
    y = np.round(np.clip(y, -1, 1 - 1 / 32768) * 32768) / 32768
    return y, r, truth


def write_wav(path, y, rate):
    import wave
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(np.round(y * 32768).clip(-32768, 32767).astype('<i2').tobytes())
