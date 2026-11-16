"""SCC の 9890h-989Fh が 9880h-988Fh のミラーかを実機で確かめるパッチを作る。

    py mksccmirror.py

patches/sccmirror.json（チップ SCC。Konami SCC。MSE+SCC で鳴らす）と patches/sccexmirror.json（チップ SCCEX。
Y8960 の SCC）を書く。書き込みは同じ。FMEngineTest に元のパッチが無いので、この道具で作る（mkawm.py と同じ扱い）。

CH.A だけを使い、周波数（80h・81h）・音量（8Ah）・有効（8Fh）をどちらの番地に書くかで区間を分ける。区間ごとに、
ミラーが効くときと効かないときで、鳴る音程か無音かが違うように値を選ぶ。注記の最初の「◯Hz」はミラーが効くときの
音程（notes.py の fexp）。両方の見込みは、パッチの "_sccmirror" に区間ごとに書き、sccmirror.py がそれと比べる。
"""
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLOCK = 3579545


def hz(tp):
    return CLOCK / (32 * (tp + 1))


def w(reg, val):
    return {"reg": f"0x{reg:02X}", "val": f"0x{val:02X}"}


def freq(base, tp):
    return [w(base + 0x00, tp & 0xFF), w(base + 0x01, tp >> 8)]


N, M = 0x80, 0x90  # 9880h 系と、そのミラーの 9890h 系


def sections():
    """(注記の要点, init, key_on, key_off, ミラーが効くときの音程, 効かないときの音程)。無音は None"""
    a, b, c, d, e = 0x1AB, 0x0FE, 0x152, 0x23C, 0x17C
    return [
        ("S1 all at 9880h-988Fh (reference)",
         freq(N, a) + [w(N + 0x0A, 15)], [w(N + 0x0F, 0x01)], [w(N + 0x0F, 0x00)], hz(a), hz(a)),
        ("S2 all at 9890h-989Fh",
         freq(N, d) + [w(N + 0x0A, 0)] + freq(M, b) + [w(M + 0x0A, 15)],
         [w(M + 0x0F, 0x01)], [w(M + 0x0F, 0x00)], hz(b), None),
        ("S3 frequency at 9890h, volume and enable at 9880h",
         freq(N, d) + freq(M, c) + [w(N + 0x0A, 15)], [w(N + 0x0F, 0x01)], [w(N + 0x0F, 0x00)], hz(c), hz(d)),
        ("S4 volume at 989Ah, frequency and enable at 9880h",
         freq(N, a) + [w(N + 0x0A, 0), w(M + 0x0A, 15)], [w(N + 0x0F, 0x01)], [w(N + 0x0F, 0x00)], hz(a), None),
        ("S5 enable at 989Fh, frequency and volume at 9880h",
         freq(N, e) + [w(N + 0x0A, 15)], [w(M + 0x0F, 0x01)], [w(M + 0x0F, 0x00)], hz(e), None),
        ("S6 all at 9880h-988Fh again",
         freq(N, a) + [w(N + 0x0A, 15)], [w(N + 0x0F, 0x01)], [w(N + 0x0F, 0x00)], hz(a), hz(a)),
    ]


def patch(chip):
    wave = [w(i, 0x7F if i < 16 else 0x80) for i in range(32)]
    channels = [{"ch": 99, "_comment": "lead (silence)", "init": [], "key_on": [], "key_off": [],
                 "note_ms": 200, "rest_ms": 0}]
    expect = []
    for i, (what, init, on, off, yes, no) in enumerate(sections()):
        label = f"{yes:.1f}Hz {what}; not mirrored: " + (f"{no:.1f}Hz" if no else "silent")
        channels.append({"ch": 0, "_comment": label, "init": (wave if i == 0 else []) + init,
                         "key_on": on, "key_off": off})
        expect.append({"label": label, "mirrored_hz": round(yes, 2), "not_mirrored_hz": round(no, 2) if no else None})
    return {
        "_comment": [f"FitomHwIF の実機の試験用。mksccmirror.py で作る。9890h-989Fh が 9880h-988Fh のミラーかを見る",
                     "CH.A だけを鳴らす。B-E は音量 0、有効は区間ごとに書く"],
        "_sccmirror": expect,
        "sample_rate": 48000,
        "global": {"note_ms": 800, "rest_ms": 200},
        "chips": {chip: {
            "_comment": "reg は 0x9800 からの位置。0x80-0x8F と、そのミラーとして試す 0x90-0x9F",
            "clock": CLOCK,
            "init": [w(0xE0, 0x00), w(N + 0x0B, 0), w(N + 0x0C, 0), w(N + 0x0D, 0), w(N + 0x0E, 0), w(N + 0x0F, 0x00)],
            "channels": channels,
        }},
    }


def main():
    for chip, name in (("SCC", "sccmirror"), ("SCCEX", "sccexmirror")):
        path = HERE / "patches" / f"{name}.json"
        path.write_text(json.dumps(patch(chip), ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
        print("wrote", path)


if __name__ == "__main__":
    main()
