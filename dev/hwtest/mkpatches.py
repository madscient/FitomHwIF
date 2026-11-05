"""FMEngineTest のパッチから、実機の試験用のパッチを patches/ に作る。

    py mkpatches.py FMENGINETEST_DIR

FMENGINETEST_DIR は FMEngineTest のリポジトリ。src/patches/ から読む。
元のパッチからの変更は二つだけ：
  - 頭に LEAD_MS の、何も書かない区間を足す。YMFM の OPL4 で、チップの初期化と同じ時刻に書いた
    最初の音が鳴らない（エンジン直でも同じ）。実機でも、初期化の直後に音を書かずに済む
  - CLOCK にあるチップのクロックを、カートリッジのクロックに替える
"""
import json, subprocess, sys
from pathlib import Path
from targets import TARGETS, CLOCK, LEAD_MS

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
    j = json.loads((src / 'src' / 'patches' / f'{orig}.json').read_text(encoding='utf-8'))
    c = j['chips'][chip]
    changes = [f'頭に {LEAD_MS} ms の空きの区間を足した']
    if chip in CLOCK:
        changes.append(f'clock を {c["clock"]} から {CLOCK[chip]} に替えた')
        c['clock'] = CLOCK[chip]
    lead = {'ch': 99, '_comment': 'lead (silence)', 'init': [], 'key_on': [], 'key_off': [],
            'note_ms': LEAD_MS, 'rest_ms': 0}
    c['channels'] = [lead] + c['channels']
    out = {'_comment': [f'FitomHwIF の実機の試験用。FMEngineTest {rev} の src/patches/{orig}.json から mkpatches.py で作った。'] + changes}
    out.update(j)
    (here / 'patches' / f'{name}.json').write_text(
        json.dumps(out, indent=2, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
    print(name, ', '.join(changes))
