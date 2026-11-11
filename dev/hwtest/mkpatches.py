"""FMEngineTest のパッチから、実機の試験用のパッチを patches/ に作る。

    py mkpatches.py FMENGINETEST_DIR

FMENGINETEST_DIR は FMEngineTest のリポジトリ。src/patches/ から読む。
元のパッチからの変更は次のものだけ（OPN_FIX・FAST_RELEASE の試験には、targets.py のそれぞれに書いたものも）：
  - 頭に LEAD_MS の、何も書かない区間を足す。YMFM の OPL4 で、チップの初期化と同じ時刻に書いた
    最初の音が鳴らない（エンジン直でも同じ）。実機でも、初期化の直後に音を書かずに済む
  - CLOCK にある試験は、クロックを装置のクロックに替える
  - SOURCE_CHIP にある試験は、元のパッチのチップの名前を替える（書き込みはそのまま）
  - SSG の区間に注記が無ければ、TP とクロックから計算した周波数を注記に書く。notes.py は注記の「◯Hz」を
    期待する周波数にするので、注記が無いと音程を比べられない
  - RELABEL にある試験は、注記の周波数をクロックの比で書き直し、元のクロックの音名を消す。同じ理由
パッチの中のチップ名は、試験の名前（PATCH_CHIP にあれば、そのチップ名）。
元のパッチが None の試験（OPL4AWM）は作らない（mkawm.py が作る）。
"""
import json, re, subprocess, sys
from pathlib import Path
from targets import TARGETS, SOURCE_CHIP, CLOCK, RELABEL, OPN_FIX, FAST_RELEASE, LEAD_MS, patch_chip

sys.stdout.reconfigure(encoding='utf-8')
src = Path(sys.argv[1])
here = Path(__file__).resolve().parent
rev = subprocess.run(['git', '-C', str(src), 'rev-parse', '--short', 'HEAD'],
                     capture_output=True, text=True, check=True).stdout.strip()
dirty = subprocess.run(['git', '-C', str(src), 'status', '--porcelain', '--', 'src/patches'],
                       capture_output=True, text=True, check=True).stdout.strip()
if dirty:
    sys.exit('FMEngineTest の src/patches に未コミットの変更がある。出所を書けないので止める')
(here / 'patches').mkdir(exist_ok=True)
for chip, (name, orig, _) in TARGETS.items():
    if orig is None:
        continue
    j = json.loads((src / 'src' / 'patches' / f'{orig}.json').read_text(encoding='utf-8'))
    out_chip = patch_chip(chip)
    src_chip = SOURCE_CHIP.get(chip, out_chip)
    if list(j['chips']) != [src_chip]:
        sys.exit(f'{orig}.json のチップが {src_chip} の 1 つだけではない（{", ".join(j["chips"])}）')
    c = j['chips'][src_chip]
    changes = [f'頭に {LEAD_MS} ms の空きの区間を足した']
    if src_chip != out_chip:
        changes.append(f'チップを {src_chip} から {out_chip} に替えた')
        j['chips'] = {out_chip: c}
    if chip in CLOCK:
        old = c['clock']
        changes.append(f'clock を {old} から {CLOCK[chip]} に替えた')
        c['clock'] = CLOCK[chip]
        if chip in RELABEL:
            for ch in c['channels']:
                # 書き直せる形は、OPM の注記 ("CH1 C4 KC=0x3e (261.6Hz)") と、音名が無く周波数が 1 つだけの注記
                # ("CH1 262Hz block=3 fnum=0x4D5") だけ。ほかの形は黙って残さずに止める
                label = ch.get('_comment', '')
                m = re.fullmatch(r'(CH\d+) \S+ (KC=0x[0-9A-Fa-f]+) \(([0-9.]+)Hz\)', label)
                hz = re.findall(r'(?<![0-9A-Za-z.])[0-9]+(?:\.[0-9]+)?Hz', label)
                if m:
                    ch['_comment'] = f'{m[1]} {m[2]} ({float(m[3]) * CLOCK[chip] / old:.1f}Hz)'
                elif len(hz) == 1 and not re.search(r'\b[A-G]#?\d\b', label):
                    ch['_comment'] = label.replace(hz[0], f'{float(hz[0][:-2]) * CLOCK[chip] / old:.1f}Hz', 1)
                else:
                    sys.exit(f'{orig}.json の注記 {label!r} を書き直せない')
            changes.append(f'注記の周波数を {CLOCK[chip]} Hz の値に書き直し、{old} Hz の音名を消した'
                           if chip == 'OPM4M' else f'注記の周波数を {CLOCK[chip]} Hz の値に書き直した')
    if chip in OPN_FIX:
        c['init'] = [{'reg': '0x2D', 'val': '0x00'}] + c['init']
        changes.append('初期化の頭に 2Dh の書き込みを足した（分周を FM 1/6・SSG 1/4 に固定）')
        ssg = [ch for ch in c['channels'] if ch.get('_comment', '').startswith('SSG CH')]
        if len(ssg) != 3:
            sys.exit(f'{orig}.json に SSG の区間が 3 つ無い')
        for ch in ssg:
            regs = {int(w['reg'], 16): int(w['val'], 16) for w in ch['init']}
            n = 'ABC'.index(ch['_comment'][6])
            tp = regs[2 * n] | (regs[2 * n + 1] & 0x0F) << 8
            ch['_comment'] = f'SSG CH{"ABC"[n]} TP=0x{tp:03X} ({c["clock"] / (32 * tp):.1f}Hz)'
        changes.append('SSG の区間の注記を、TP とクロックから計算した周波数に書き直した')
    if chip in FAST_RELEASE:
        n = 0
        for ch in c['channels']:
            for w in ch.get('init', []):
                r = int(w['reg'], 16)
                # 80h〜8Eh は SL (上位 4 bit) と RR (下位 4 bit)。下位 2 bit が 3 の番地は無い
                if 0x80 <= r <= 0x8E and r & 3 != 3:
                    w['val'] = f'0x{int(w["val"], 16) | 0x0F:02X}'
                    n += 1
        if n == 0:
            sys.exit(f'{orig}.json に 80h〜8Eh の書き込みが無い')
        changes.append('FM の音の RR を 15 にした（キーオフの後の音が次の区間に重ならないように）')
    if src_chip == 'SSG' and any('_comment' not in ch for ch in c['channels']):
        for ch in c['channels']:
            if '_comment' in ch:
                continue
            regs = {int(w['reg'], 16): int(w['val'], 16) for w in ch['init']}
            n = ch['ch']
            tp = regs[2 * n] | (regs[2 * n + 1] & 0x0F) << 8
            ch['_comment'] = f'CH {"ABC"[n]} TP=0x{tp:03X} ({c["clock"] / (16 * tp):.1f}Hz)'
        changes.append('注記の無い区間に、TP とクロックから計算した周波数を書いた')
    lead = {'ch': 99, '_comment': 'lead (silence)', 'init': [], 'key_on': [], 'key_off': [],
            'note_ms': LEAD_MS, 'rest_ms': 0}
    c['channels'] = [lead] + c['channels']
    out = {'_comment': [f'FitomHwIF の実機の試験用。FMEngineTest {rev} の src/patches/{orig}.json から mkpatches.py で作った。'] + changes}
    out.update(j)
    (here / 'patches' / f'{name}.json').write_text(
        json.dumps(out, indent=2, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    print(name, ', '.join(changes))
