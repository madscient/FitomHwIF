"""OPZ（YM2414）のキーオンの方式・左右の出力・打ち直しのダンプを実機で見分けるパッチと、周波数の試験のパッチを作る。

    py mkopz.py

patches/opzfreq.json（試験 OPZFREQ）は、倍率のモードの MUL・FINE・DT2 と、固定周波数のモードの FXR・FXF・FINE の
組み合わせを 1 区間ずつ鳴らす。区間ごとに、YM2414-LLE の読みの周波数と Undocumented Sound Chips の式の周波数を
"_opzfreq" に書く（判定は opzfreq.py）。以下は OPZKEY・OPMKEY の説明。

patches/opzkey.json（チップ OPZ。SPFM Light の RE1-YM2151 に載せた YM2414 で鳴らす）と、同じ書き込みを OPM で鳴らす
patches/opmkey.json（チップ OPM。本物の YM2151 を載せた RE1-YM2151 で鳴らす）を書く。OPM は振る舞いがデータシートで
決まっているので、録音の L/R の結線、判定の道具が実機の録音を正しく分けるか、打ち直しでリリースを引き継ぐ側の実例を、
OPZ と同じ台とアナログの経路で確かめる対照にする。OPM 版は、OPZ にしか無いレジスタ（00h〜07h・0Ah・15h・16h・17h など）を
書かず、01h（OPM のテストレジスタ）に 00h を書く。
FMEngineTest の opz.json は OPN のレジスタの形（A0h・A4h の F-Number、28h のキーオン）で書かれていて OPZ には使えないので、
この道具で作る（mksccmirror.py と同じ扱い）。

資料（ymfm、sr4 の解析、oykenkyu の記事、Undocumented Sound Chips）が食い違う所を、区間ごとに書き方を変えて鳴らす。
区間の種類と群は、パッチの "_opzkey" に書く。見込みは、opzkey.py が区間の書き込みそのものを仮説ごとの模型に通して出す
（区間ごとに見込みを手で書かない）。

  MARK  どの仮説でも鳴る書き方（08h と 20h の bit6 の両方でキーオン）。位置合わせの目印。頭と尻に置く
  K     キーオンの方式。08h だけ、20h の bit6 だけ、両方で入れて片方で切る、08h のスロットマスク
  P     左右の出力。20h の bit7・bit6 と 30h の bit0 の 6 通りを、テストレジスタ（0Ah・15h）の 4 通りの値で
  D     打ち直し。リリースの途中で打ち直し、打ち直した瞬間に音が落ち込むか（フォースダンプ）を見る。A で鳴らして
        離し、B で打ち直す。B の区間は初期化を書かない
  S     キーオンしない区間。D の組の間に置き、前の組のリリースの尾を RR 最速で消す

どの区間も CH0 の C2（スロットの位置 18h）だけを、正弦波（波形 0）・ALG 7・MUL 1 で鳴らす。ほかの 3 つのオペレータは
TL 7Fh・AR 0。区間の頭で、08h に CH を書いてから、20h の bit6 を 0 にして、オペレータを書き直す（前の区間の音を止め、
ymfm の 08h の書き込みが戻す E0h〜FFh を書き直す）。D の B の区間だけは書き直さない。
00h〜07h は旧 FITOM と同じ 10h を書く（意味は確かめていない）。テストレジスタは、K・D・MARK では TX81Z の初期化と
同じ値（0Ah = 04h、15h = 01h。sr4 の解析）。
"""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLOCK = 3579545
CH = 0
OP_OFFSETS = (0x00, 0x08, 0x10, 0x18)   # M1・M2・C1・C2
SOUND_OP = 0x18
TL = 0x08
AR_FAST, RR_FAST = 0x1F, 0x0F
D_AR, D_RR = 0x0C, 0x04     # 打ち直しの区間。値の選び方は opzkey.py の説明
TX81Z = (0x04, 0x01)        # (0Ah, 15h)
MODES = [TX81Z, (0x00, 0x00), (0x04, 0x00), (0x00, 0x01)]

# KC の下位 4bit の音名コード -> C# からの半音
NOTE_CODE = {0: 0, 1: 1, 2: 2, 4: 3, 5: 4, 6: 5, 8: 6, 9: 7, 10: 8, 12: 9, 13: 10, 14: 11}
MARK_KC = 0x4A
# 50Hz・60Hz の倍音から 1.5% 以上離れた音。隣の区間と重ならないよう、K と P はこれを順に使う
KCS = [0x40, 0x41, 0x42, 0x44, 0x46, 0x48, 0x4C, 0x4E, 0x51, 0x52, 0x59]
# 打ち直しの 2 組は音程を分ける。前の組の B のリリース（RR 4）が次の組の A まで残るため
D_KCS = {'D1': 0x61, 'D2': 0x5C}


def kc_hz(kc):
    """KC = 4Ah が 440Hz（3.579545MHz）の平均律。ymfm の表では 4Ah は 439.94Hz"""
    s = (kc >> 4) * 12 + NOTE_CODE[kc & 0x0F]
    return 440.0 * 2 ** ((s - 56) / 12)


def w(reg, val):
    return {"reg": f"0x{reg:02X}", "val": f"0x{val:02X}"}


def r20(b7, b6):
    return (0x80 if b7 else 0) | (0x40 if b6 else 0) | 0x07


def operators(ar, rr):
    out = []
    for off in OP_OFFSETS:
        s, sound = CH + off, off == SOUND_OP
        out += [w(0x40 + s, 0x80), w(0x40 + s, 0x01), w(0x60 + s, TL if sound else 0x7F),
                w(0x80 + s, ar if sound else 0x00), w(0xA0 + s, 0x00), w(0xC0 + s, 0x00), w(0xC0 + s, 0x20),
                w(0xE0 + s, rr if sound else 0x0F)]
    return out


def e0(rr):
    return [w(0xE0 + CH + off, rr if off == SOUND_OP else 0x0F) for off in OP_OFFSETS]


def setup(chip, kc, mode, b7, b6, m, ar, rr):
    test = [w(0x0A, mode[0]), w(0x15, mode[1])] if chip == 'OPZ' else []
    return (test + [w(0x08, CH), w(0x20 + CH, r20(False, False))]
            + operators(ar, rr)
            + [w(0x38 + CH, 0x00), w(0x38 + CH, 0x84), w(0x28 + CH, kc), w(0x30 + CH, m), w(0x20 + CH, r20(b7, b6))])


def keys(method, b7, rr):
    """(key_on, key_off)"""
    on08, off08 = [w(0x08, 0x78 | CH)], [w(0x08, CH)]
    on20, off20 = [w(0x20 + CH, r20(b7, True))], [w(0x20 + CH, r20(b7, False))]
    if method == 'kon08':
        return on08, off08
    if method == 'kon20':
        return on20, off20
    if method == 'on_both_off20':
        return on08 + on20, off20
    if method == 'on_both_off08':
        return on08 + on20, off08
    if method == 'hybrid':
        return on08 + e0(rr) + on20, off08 + e0(rr) + off20
    if method == 'none':
        return [], []
    if method.startswith('mask'):
        return [w(0x08, int(method[4:], 16) | CH)], off08
    raise ValueError(method)


def sections():
    """(群, 名前, 説明, KC, mode（0Ah・15h）, 20h の bit7, 20h の bit6（初期化で書く値）, 30h の bit0, 方式, note, rest)"""
    out = [('MARK', 'MARK1', 'both 08h and 20h bit6 (alignment)', MARK_KC, TX81Z, 1, 0, 1, 'hybrid', 600, 400)]
    k = [('K1', 'legacy FITOM: 20h=C7h, key by 08h', 1, 1, 'kon08'),
         ('K2', 'key by 08h, 20h bit6=0', 1, 0, 'kon08'),
         ('K3', 'key by 20h bit6 only (08h=ch)', 1, 0, 'kon20'),
         ('K4', 'on by 08h+20h, off by 20h only', 1, 0, 'on_both_off20'),
         ('K5', 'on by 08h+20h, off by 08h only', 1, 0, 'on_both_off08'),
         ('K6', '08h slot mask 40h (C2 only)', 1, 0, 'mask40'),
         ('K7', '08h slot mask 38h (all but C2)', 1, 0, 'mask38')]
    i = 0
    for name, what, b7, b6, method in k:
        out.append(('K', name, what, KCS[i % len(KCS)], TX81Z, b7, b6, 1, method, 600, 400))
        i += 1
    for mi, mode in enumerate(MODES):
        for pi, (b7, b6, m) in enumerate([(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0), (0, 0, 1), (1, 1, 1)]):
            what = f"0Ah={mode[0]:02X}h 15h={mode[1]:02X}h 20h b7={b7} b6={b6} 30h b0={m}, key by 08h"
            out.append(('P', f"P{mi + 1}{pi + 1}", what, KCS[i % len(KCS)], mode, b7, b6, m, 'kon08', 500, 300))
            i += 1
    for name, method, b6 in (('D1', 'hybrid', 0), ('D2', 'kon08', 0)):
        if name != 'D1':
            # 前の組の B のリリースの尾は、次の初期化で音程だけ替わって鳴り続ける。キーオンせずに RR を最速にする区間で消す
            out.append(('S', f"S{name}", 'no key on, fast release (cuts the previous tail)', KCS[i % len(KCS)],
                        TX81Z, 1, 0, 1, 'none', 300, 100))
            i += 1
        out.append(('D', f"{name}A", f"slow release, then retrigger in {name}B ({method})", D_KCS[name], TX81Z,
                    1, b6, 1, method, 400, 150))
        out.append(('D', f"{name}B", f"retrigger during release ({method}), no init", D_KCS[name], TX81Z,
                    1, b6, 1, method, 400, 600))
    out.append(('MARK', 'MARK2', 'both 08h and 20h bit6 (alignment)', MARK_KC, TX81Z, 1, 0, 1, 'hybrid', 600, 400))
    return out


def patch(chip):
    chip_init, chip_what = chip_init_regs(chip)
    channels = [{"ch": 99, "_comment": "lead (silence)", "init": [], "key_on": [], "key_off": [],
                 "note_ms": 200, "rest_ms": 0}]
    expect = []
    for group, name, what, kc, mode, b7, b6, m, method, note, rest in sections():
        d = group == 'D'
        ar, rr = (D_AR, D_RR) if d else (AR_FAST, RR_FAST)
        f = kc_hz(kc)
        label = f"{f:.1f}Hz {name} {what}"
        on, off = keys(method, b7, rr)
        init = [] if name.endswith('B') and d else setup(chip, kc, mode, b7, b6, m, ar, rr)
        channels.append({"ch": CH, "_comment": label, "init": init, "key_on": on, "key_off": off,
                         "note_ms": note, "rest_ms": rest})
        expect.append({"label": label, "group": group, "name": name, "hz": round(f, 2), "method": method})
    return {
        "_comment": ["FitomHwIF の実機の試験用。mkopz.py で作る。OPZ のキーオンの方式・左右の出力・打ち直しのダンプを見る",
                     "CH0 の C2 だけを正弦波で鳴らす。区間の頭で前の音を止めて、オペレータを書き直す（D の B の区間を除く）"],
        "_opzkey": expect,
        "sample_rate": 48000,
        "global": {"note_ms": 600, "rest_ms": 400},
        "chips": {chip: {
            "_comment": chip_what,
            "clock": CLOCK,
            "init": chip_init,
            "channels": channels,
        }},
    }


def chip_init_regs(chip):
    """(チップの初期化の書き込み, 説明)"""
    silent = []
    for ch in range(8):
        for off in OP_OFFSETS:
            silent += [w(0x60 + ch + off, 0x7F), w(0x80 + ch + off, 0x00), w(0xE0 + ch + off, 0x0F)]
        silent += [w(0x08, ch), w(0x20 + ch, 0x07), w(0x38 + ch, 0x00), w(0x38 + ch, 0x84), w(0x30 + ch, 0x00)]
    lfo = [w(0x0F, 0x00), w(0x14, 0x70), w(0x18, 0x00), w(0x19, 0x00), w(0x19, 0x80), w(0x1B, 0x00)]
    if chip == 'OPZ':
        return ([w(0x09, 0x00), w(0x0A, TX81Z[0]), w(0x15, TX81Z[1]), w(0x1C, 0x00), w(0x1E, 0x00),
                 w(0x16, 0x00), w(0x17, 0x00), w(0x17, 0x80)] + lfo + [w(ch, 0x10) for ch in range(8)] + silent,
                "初期化は TX81Z と同じ（sr4 の解析）。LFO を止め、00h〜07h に 10h、全チャンネルを鳴らさない状態にする")
    return ([w(0x01, 0x00)] + lfo + silent,
            "OPM の対照。01h = 00h、LFO を止め、全チャンネルを鳴らさない状態にする。OPZ にしか無いレジスタは書かない")


# ---- 周波数の試験（OPZFREQ） ----------------------------------------------------------------------
# 倍率のモード（80h の bit5 = 0）：(MUL, FINE, DT2)。KC は 4Ah（A4）
FREQ_RATIO = [(1, 1, 0), (1, 8, 0), (1, 15, 0), (2, 0, 0), (2, 4, 0), (2, 8, 0), (3, 8, 0), (0, 0, 0), (0, 8, 0),
              (1, 0, 1), (1, 8, 1), (1, 8, 3), (2, 8, 2)]
# 固定周波数のモード（80h の bit5 = 1）：(FXR, FXF, FINE)。録音の経路の低域で削られないよう 250Hz 以上にする
FREQ_FIXED = [(4, 1, 0), (4, 1, 8), (5, 2, 4), (3, 4, 0), (3, 4, 4), (6, 1, 4), (5, 0, 0), (5, 0, 8)]
DT2_CENTS = [0, 384, 500, 608]          # 1/768 オクターブ。OPM の DT2 と同じ
PAGE_FT_STEP = [64, 88, 106, 118]        # Undocumented Sound Chips の表の FT の刻み（2^(n/768) − 1）
BASE_HZ = 439.94                         # KC = 4Ah の ymfm の表の値（3.579545MHz）


def freq_predict(kind, a, b, c):
    """(LLE の読みの周波数, Undocumented Sound Chips の式の周波数)。3.579545MHz のとき"""
    if kind == 'ratio':
        mul, ft, dt2 = a, b, c
        m = mul if mul else 0.5
        d = 2 ** (DT2_CENTS[dt2] / 768)
        return BASE_HZ * d * (m + ft / 16), BASE_HZ * m * (d + ft * (2 ** (PAGE_FT_STEP[dt2] / 768) - 1))
    fxr, fxf, ft = a, b, c
    m = fxf if fxf else 0.5
    return CLOCK / 64 * 300 * 2 ** fxr * (m + ft / 16) / 2 ** 20, 2 ** fxr * fxf * 16 + ft


def freq_section(kind, a, b, c):
    """CH0 の C2 を鳴らす区間の (init, key_on, key_off)。キーオンは 08h と 20h の bit6 の両方（ymfm でも鳴るように）"""
    s = SOUND_OP
    init = [w(0x0A, TX81Z[0]), w(0x15, TX81Z[1]), w(0x08, CH), w(0x20 + CH, 0x87)]
    for off in OP_OFFSETS[:3]:
        init += [w(0x60 + CH + off, 0x7F), w(0x80 + CH + off, 0x00), w(0xE0 + CH + off, 0x0F)]
    if kind == 'ratio':
        init += [w(0x40 + s, 0x80 | b), w(0x40 + s, a), w(0x80 + s, 0x1F), w(0xC0 + s, c << 6)]
    else:
        init += [w(0x40 + s, 0x80 | c), w(0x40 + s, (a << 4) | b), w(0x80 + s, 0x3F), w(0xC0 + s, 0x00)]
    init += [w(0xC0 + s, 0x20), w(0x60 + s, TL), w(0xA0 + s, 0x00), w(0xE0 + s, 0x0F),
             w(0x38 + CH, 0x00), w(0x38 + CH, 0x84), w(0x28 + CH, MARK_KC), w(0x30 + CH, 0x01)]
    on = [w(0x08, 0x78 | CH), w(0xE0 + s, 0x0F), w(0x20 + CH, 0xC7)]
    off = [w(0x08, CH), w(0xE0 + s, 0x0F), w(0x20 + CH, 0x87)]
    return init, on, off


def freq_patch():
    cases = ([('MARK', 'MARK1', 'ratio', (1, 0, 0))]
             + [('F', f"F{i + 1:02d}", 'ratio', p) for i, p in enumerate(FREQ_RATIO)]
             + [('F', f"F{len(FREQ_RATIO) + i + 1:02d}", 'fixed', p) for i, p in enumerate(FREQ_FIXED)]
             + [('MARK', 'MARK2', 'ratio', (1, 0, 0))])
    channels = [{"ch": 99, "_comment": "lead (silence)", "init": [], "key_on": [], "key_off": [],
                 "note_ms": 200, "rest_ms": 0}]
    expect = []
    for group, name, kind, p in cases:
        lle, page = freq_predict(kind, *p)
        what = (f"ratio MUL={p[0]} FINE={p[1]} DT2={p[2]}" if kind == 'ratio'
                else f"fixed FXR={p[0]} FXF={p[1]} FINE={p[2]}")
        label = f"{lle:.1f}Hz {name} {what}"
        init, on, off = freq_section(kind, *p)
        channels.append({"ch": CH, "_comment": label, "init": init, "key_on": on, "key_off": off,
                         "note_ms": 600, "rest_ms": 200})
        expect.append({"label": label, "group": group, "name": name, "kind": kind, "params": list(p),
                       "hz": round(lle, 3), "lle_hz": round(lle, 3), "page_hz": round(page, 3)})
    chip_init, chip_what = chip_init_regs('OPZ')
    return {
        "_comment": ["FitomHwIF の実機の試験用。mkopz.py で作る。OPZ の倍率（MUL・FINE・DT2）と固定周波数（FXR・FXF・FINE）で鳴る周波数を見る",
                     "CH0 の C2 だけを正弦波で鳴らす。見込みは YM2414-LLE の読みと Undocumented Sound Chips の式の 2 つ（_opzfreq）"],
        "_opzfreq": expect,
        "sample_rate": 48000,
        "global": {"note_ms": 600, "rest_ms": 200},
        "chips": {"OPZ": {"_comment": chip_what, "clock": CLOCK, "init": chip_init, "channels": channels}},
    }


def main():
    for chip, name in (("OPZ", "opzkey"), ("OPM", "opmkey")):
        path = HERE / "patches" / f"{name}.json"
        path.write_text(json.dumps(patch(chip), ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
        print("wrote", path)
    path = HERE / "patches" / "opzfreq.json"
    path.write_text(json.dumps(freq_patch(), ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
    print("wrote", path)


if __name__ == "__main__":
    main()
