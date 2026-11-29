"""パッチを FMEngineTest の順（チップの初期化、区間ごとに init と key_on、note_ms 後に key_off）の時刻表にする。
    py timeline.py PATCH.json OUT.txt  -> 最後の区間の終わり（ms）を出す
opzrender と lle_render の入力。書き込みにかかる時間は入れない（オフライン描画と同じ）。
"""
import json, sys
from pathlib import Path

j = json.loads(Path(sys.argv[1]).read_text(encoding='utf-8'))
g = j.get('global', {})
gn, gr = g.get('note_ms', 800), g.get('rest_ms', 200)
lines, t = [], 0
for chip, c in j['chips'].items():
    for r in c.get('init', []):
        lines.append((0, r))
    for ch in c.get('channels', []):
        n, rest = ch.get('note_ms', gn), ch.get('rest_ms', gr)
        for r in ch.get('init', []) + ch.get('key_on', []):
            lines.append((t, r))
        for r in ch.get('key_off', []):
            lines.append((t + n, r))
        t += n + rest
with open(sys.argv[2], 'w', encoding='ascii') as f:
    for tt, r in lines:
        f.write(f"{tt} {int(r['reg'], 16):X} {int(r['val'], 16):X}\n")
print(t)
