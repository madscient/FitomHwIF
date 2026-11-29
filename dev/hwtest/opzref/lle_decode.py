"""lle_render の記録を WAV にする。py lle_decode.py BIN OUT.wav
SH1・SH2 の立ち下がりで、直前の 13 ビット（古い方から仮数の bit0..9、指数の bit0..2）を取り、(仮数 − 512) << 指数。
右は SH1、左は SH2。LLE では 20h の bit7 で選ばれる側（ro）の語が SH1 に出る（描画の P11・P12 で確かめた）ので、
opzkey.py の模型 lle（bit7 が R）と同じ向きにする。実機の端子の左右とは限らない（../../plan.md の「OPZ（YM2414）の実チップの
試験」の未決事項）。"""
import sys, wave
import numpy as np

dt = np.dtype([('k', 'u1'), ('sr', '<u4'), ('sf', '<u4')])
a = np.fromfile(sys.argv[1], dtype=dt)


def dec(words):
    w = words.astype(np.int64)
    e = ((w >> 2) & 1) | (((w >> 1) & 1) << 1) | ((w & 1) << 2)
    m = np.zeros_like(w)
    for i in range(10):
        m |= ((w >> (12 - i)) & 1) << i
    return (m - 512) << e


ch = [dec(a['sr'][a['k'] == k]) for k in (0x02, 0x01)]
n = min(len(c) for c in ch)
x = np.stack([c[:n] for c in ch], axis=1)
x = np.clip(x // 4, -32768, 32767).astype('<i2')
with wave.open(sys.argv[2], 'wb') as wv:
    wv.setnchannels(2)
    wv.setsampwidth(2)
    wv.setframerate(55930)
    wv.writeframes(x.tobytes())
print(n, 'frames, peak', int(np.abs(x).max()))
