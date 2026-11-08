"""実機（MSXGCA）で鳴らすためのプロファイルとテストスイートを RUN_DIR に作る。走らせはしない。

    py mkhw.py RUN_DIR --port COMn --cartridge NAME [--chip CHIP ...] [--cartridge-slot 1] [--repos DIR]

NAME は msxgca_cartridges.json の name（MSE+FM-PAC、MSE+FS-CA1、MoonSound など）。
鳴らすチップは、省くと MSE のもの（名前が MSE/ で始まる）を除いたすべて。MSE 単体では、パッチのあるチップすべて。
--chip には、チップの名前（MSE/OPLL など）か、カートリッジに 1 つしかない種類（OPLL など）を書く。
FMEngineTest はチップの種類でデバイスを開くので、同じ種類のチップは 1 回に 1 つだけ。
カートリッジは 1 回に 1 本。--port は必須（省くと fitom_hw.dll が VID:PID で MGA を探して電源を入れる）。
RUN_DIR に fitom_hw.dll と隣のファイル、FMEngineTest.exe、パッチ、hw_<NAME>.json（プロファイル）、
suite_hw_<NAME>.json を置く。スイートはリアルタイム再生（fitom_hw.dll はオフライン描画を持たない）。
FM-PAC と FS-CA1 のチップには、先頭の空き（lead）を 3000ms に延ばしたパッチを書く（--lead-ms で変える）。

HWPlugin_Open の JSON には port を書かず、インターフェースの番号で開く（プロファイルに 1 つだけ置く）。
Open の port は、コントローラが返すポート名と文字列で比べるので、表記が違うと開けないため。
"""
import argparse, json, shutil, sys
from pathlib import Path
from targets import TARGETS
import notes

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

# 電源を入れてから音が出口に届くまでの間を、プラグインは待たない。先頭の空き (lead) を延ばして吸収する。
# FM-PAC は約 1.5 秒、FS-CA1 は約 2.2 秒 (この間は約 49dB 絞られる。書き込みは届く)
LEAD_MS = {'FM-PAC/OPLL': 3000, 'FS-CA1/Y8950': 3000}


def chip_name(c):
    return c.get('name', c['chip'])


def find_chip(cart, key):
    """fitom_hw.dll の CartridgeDef::chipIndex と同じ選び方"""
    for c in cart['chips']:
        if chip_name(c) == key:
            return c
    hits = [c for c in cart['chips'] if c['chip'] == key]
    if len(hits) != 1:
        sys.exit(f'{cart["name"]} に {key} が' + ('無い' if not hits else '2 つ以上ある。名前で書く'))
    return hits[0]


def chip_clock(cart, c):
    if c['clock'] != 'slot':
        return c['clock']
    return cart['slot_clock'] // c.get('clock_divider', 1)


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    sys.stderr.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('run_dir')
    ap.add_argument('--port', required=True)
    ap.add_argument('--cartridge', required=True)
    ap.add_argument('--chip', action='append', default=[])
    ap.add_argument('--cartridge-slot', type=int, default=1)
    ap.add_argument('--repos', default=str(HERE.parents[2]))
    ap.add_argument('--lead-ms', type=int, default=None,
                    help='パッチの先頭の空き (lead、ch 99) の長さ [ms]。省略時は LEAD_MS、無ければパッチのまま')
    ap.add_argument('--plugin-dir', default=str(ROOT / 'build' / 'Release'))
    a = ap.parse_args()
    run, plugin_dir, repos = Path(a.run_dir), Path(a.plugin_dir), Path(a.repos)

    defs = json.loads((plugin_dir / 'msxgca_cartridges.json').read_text(encoding='utf-8'))
    cart = next((c for c in defs['cartridges'] if c['name'] == a.cartridge), None)
    if cart is None:
        sys.exit(f'{a.cartridge} は {plugin_dir / "msxgca_cartridges.json"} に無い')

    if a.chip:
        chips = [find_chip(cart, k) for k in a.chip]
    else:
        chips = [c for c in cart['chips'] if not chip_name(c).startswith('MSE/')]
        if not chips:
            chips = [c for c in cart['chips'] if c['chip'] in TARGETS]
    kinds = [c['chip'] for c in chips]
    if len(set(kinds)) != len(kinds):
        sys.exit(f'同じ種類のチップを 2 つ選んでいる（{", ".join(chip_name(c) for c in chips)}）。--chip で 1 つにする')

    (run / 'patches').mkdir(parents=True, exist_ok=True)
    for f in plugin_dir.glob('*.dll'):
        shutil.copy2(f, run / f.name)
    for f in ('msxgca_cartridges.json', 'chip_waits.json'):
        shutil.copy2(plugin_dir / f, run / f)
    for f in ('FMEngineTest.exe', 'rtaudio.dll'):
        shutil.copy2(repos / 'FMEngineTest' / 'build' / 'bin' / 'Release' / f, run / f)

    slots, opens, patches, total_ms = [], {}, [], 0
    for i, c in enumerate(chips):
        chip = c['chip']
        if chip not in TARGETS:
            sys.exit(f'{chip} の試験用パッチが無い（targets.py）')
        patch = TARGETS[chip][0]
        pj = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))
        clock = chip_clock(cart, c)
        if pj['chips'][chip]['clock'] != clock:
            sys.exit(f'{chip}: パッチの clock {pj["chips"][chip]["clock"]} がカートリッジの {clock} と違う。'
                     'FMEngineTest はこのチップを飛ばす')
        dst = run / 'patches' / f'{patch}.json'
        lead_ms = a.lead_ms if a.lead_ms is not None else LEAD_MS.get(chip_name(c))
        if lead_ms is None:
            shutil.copy2(HERE / 'patches' / f'{patch}.json', dst)
        else:
            lead = [ch for ch in pj['chips'][chip]['channels'] if ch['ch'] == 99]
            if len(lead) != 1:
                sys.exit(f'{patch}.json に lead (ch 99) が 1 つだけ無い')
            lead[0]['note_ms'] = lead_ms
            dst.write_text(json.dumps(pj, indent=2, ensure_ascii=False), encoding='utf-8')
        slots.append({'slot': i, 'cartridge': a.cartridge, 'chip': chip_name(c), 'cartridge_slot': a.cartridge_slot})
        opens[chip] = {'type': 'MSXGCA', 'slot': i}
        patches.append(f'patches/{patch}.json')
        s = notes.schedule(run / 'patches' / f'{patch}.json')
        total_ms += s[-1]['t_on'] + s[-1]['note'] + s[-1]['rest']

    safe = a.cartridge.replace('+', 'P')
    profile = {'interfaces': [{'type': 'MSXGCA', 'port': a.port, 'slots': slots}]}
    (run / f'hw_{safe}.json').write_text(json.dumps(profile, indent=2), encoding='utf-8')
    suite = {'test_suite': [{'plugin': 'fitom_hw.dll', 'profile': f'hw_{safe}.json', 'open': opens,
                             'patches': patches}]}
    (run / f'suite_hw_{safe}.json').write_text(json.dumps(suite, indent=2), encoding='utf-8')
    print(f'作った：{run / f"hw_{safe}.json"}、{run / f"suite_hw_{safe}.json"}')
    print(f'鳴らす時間は約 {total_ms / 1000:.1f} 秒（リアルタイム再生の眠りの誤差の分だけ延びる）')
    print(f'走らせる（RUN_DIR で）：FMEngineTest.exe suite_hw_{safe}.json')


if __name__ == '__main__':
    main()
