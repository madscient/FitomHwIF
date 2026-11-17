"""OPL2 の 9 チャンネルの音量が揃っているかを実機で確かめるパッチを作る。

    py mkchvol.py

patches/opl2chvol.json（チップ OPL2。YM3812。SPFM Light の RE1-YM3812_3526 で鳴らす）と patches/opl2exchvol.json
（チップ OPL2EX。Y8960）を書く。書き込みは同じ。FMEngineTest に元のパッチが無いので、この道具で作る（mksccmirror.py と
同じ扱い）。

各チャンネルで、キャリアだけ（CAR）とモジュレータだけ（MOD）を、同じ音程・同じ音色の正弦波で 1 区間ずつ鳴らす。
CON = 1 で、鳴らさない側のオペレータは TL = 63・AR = 0 にする（AR = 0 だとキーオンしても減衰の最大から上がらない）。
録音の利得のゆっくりした揺れを除くため、試す区間の前に毎回、CH0 のキャリアの基準の区間（REF）を挟み、最後にも 1 つ置く。
chvol.py は、試す区間を前後の基準の平均と比べる。最初と最後の目印（MARK）は、位置合わせ用に音程を変えてある。
区間の並びと見込みは、パッチの "_chvol" に書く。
"""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLOCK = 3579545
BLOCK = 4
TEST_FNUM = 0x1B3   # 330.0Hz。50Hz・60Hz の倍音（300・350・360Hz）から 6% 以上離れている
MARK_FNUM = 0x159   # 261.7Hz。試す音程と離して、位置合わせで取り違えないようにする
MOD_OFFSET = [0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12]


def hz(fnum):
    return fnum * CLOCK / 72 / (1 << (20 - BLOCK))


def w(reg, val):
    return {"reg": f"0x{reg:02X}", "val": f"0x{val:02X}"}


def operator(off, sound):
    """鳴らす側は AR 15・DR 0・SL 0・持続（EG-TYP 1）・RR 15・TL 0。鳴らさない側は TL 63・AR 0"""
    return [w(0x20 + off, 0x21), w(0x40 + off, 0x00 if sound else 0x3F),
            w(0x60 + off, 0xF0 if sound else 0x00), w(0x80 + off, 0x0F), w(0xE0 + off, 0x00)]


def segment(label, ch, which, fnum):
    off = MOD_OFFSET[ch]
    init = (operator(off, which == 'mod') + operator(off + 3, which == 'car')
            + [w(0xC0 + ch, 0x31), w(0xA0 + ch, fnum & 0xFF)])
    hi = (BLOCK << 2) | (fnum >> 8)
    return {"ch": ch, "_comment": label, "init": init,
            "key_on": [w(0xB0 + ch, 0x20 | hi)], "key_off": [w(0xB0 + ch, hi)]}


def sections():
    """(区間の種類, チャンネル, 鳴らすオペレータ, F-num)。種類は mark・ref・car・mod"""
    out = [('mark', 0, 'car', MARK_FNUM)]
    for which in ('car', 'mod'):
        for ch in range(9):
            out += [('ref', 0, 'car', TEST_FNUM), (which, ch, which, TEST_FNUM)]
    out += [('ref', 0, 'car', TEST_FNUM), ('mark', 0, 'car', MARK_FNUM)]
    return out


def patch(chip):
    silent = []
    for ch in range(9):
        silent += operator(MOD_OFFSET[ch], False) + operator(MOD_OFFSET[ch] + 3, False) + [w(0xB0 + ch, 0x00)]
    channels = [{"ch": 99, "_comment": "lead (silence)", "init": [], "key_on": [], "key_off": [],
                 "note_ms": 200, "rest_ms": 0}]
    expect = []
    nref = nmark = 0
    for kind, ch, which, fnum in sections():
        f = hz(fnum)
        if kind == 'ref':
            nref += 1
            label = f"{f:.1f}Hz REF{nref:02d} CH0 carrier (reference)"
        elif kind == 'mark':
            nmark += 1
            label = f"{f:.1f}Hz MARK{nmark} CH0 carrier (alignment)"
        else:
            label = f"{f:.1f}Hz {kind.upper()} CH{ch} ({'carrier' if which == 'car' else 'modulator'} only)"
        channels.append(segment(label, ch, which, fnum))
        expect.append({"label": label, "kind": kind, "ch": ch, "hz": round(f, 2)})
    return {
        "_comment": ["FitomHwIF の実機の試験用。mkchvol.py で作る。OPL2 の 9 チャンネルの音量が揃っているかを見る",
                     "各チャンネルのキャリアだけとモジュレータだけを、同じ音程で鳴らす。試す区間の前に CH0 の基準を挟む"],
        "_chvol": expect,
        "sample_rate": 48000,
        "global": {"note_ms": 500, "rest_ms": 200},
        "chips": {chip: {
            "_comment": "01h = 00h（波形選択を切る）、08h = 00h、BDh = 00h（リズムを切る）。全チャンネルのオペレータを鳴らさない側にしてから始める",
            "clock": CLOCK,
            "init": [w(0x01, 0x00), w(0x08, 0x00), w(0xBD, 0x00)] + silent,
            "channels": channels,
        }},
    }


def main():
    for chip, name in (("OPL2", "opl2chvol"), ("OPL2EX", "opl2exchvol")):
        path = HERE / "patches" / f"{name}.json"
        path.write_text(json.dumps(patch(chip), ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
        print("wrote", path)


if __name__ == "__main__":
    main()
