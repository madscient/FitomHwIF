"""実機（MSXGCA）で鳴らすためのプロファイルとテストスイートを RUN_DIR に作る。走らせはしない。

    py mkhw.py RUN_DIR --port COMn --cartridge NAME [--cartridge-slot 1] [--repos DIR]

NAME は msxgca_cartridges.json の name（FM-PAC、FS-CA1、SFG-01、SFG-05、Makoto、MoonSound、SCC、SCC+）。
カートリッジは 1 回に 1 本。--port は必須（省くと fitom_hw.dll が VID:PID で MGA を探して電源を入れる）。
RUN_DIR に fitom_hw.dll と隣のファイル、FMEngineTest.exe、パッチ、hw_<NAME>.json（プロファイル）、
suite_hw_<NAME>.json を置く。スイートはリアルタイム再生（fitom_hw.dll はオフライン描画を持たない）。

HWPlugin_Open の JSON には port を書かず、インターフェースの番号で開く（プロファイルに 1 つだけ置く）。
Open の port は、コントローラが返すポート名と文字列で比べるので、表記が違うと開けないため。
"""
import argparse, json, shutil, sys
from pathlib import Path
from targets import TARGETS
import notes

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('run_dir')
    ap.add_argument('--port', required=True)
    ap.add_argument('--cartridge', required=True)
    ap.add_argument('--cartridge-slot', type=int, default=1)
    ap.add_argument('--repos', default=str(HERE.parents[2]))
    ap.add_argument('--plugin-dir', default=str(ROOT / 'build' / 'Release'))
    a = ap.parse_args()
    run, plugin_dir, repos = Path(a.run_dir), Path(a.plugin_dir), Path(a.repos)

    defs = json.loads((plugin_dir / 'msxgca_cartridges.json').read_text(encoding='utf-8'))
    cart = next((c for c in defs['cartridges'] if c['name'] == a.cartridge), None)
    if cart is None:
        sys.exit(f'{a.cartridge} は {plugin_dir / "msxgca_cartridges.json"} に無い')

    (run / 'patches').mkdir(parents=True, exist_ok=True)
    for f in plugin_dir.glob('*.dll'):
        shutil.copy2(f, run / f.name)
    shutil.copy2(plugin_dir / 'msxgca_cartridges.json', run / 'msxgca_cartridges.json')
    for f in ('FMEngineTest.exe', 'rtaudio.dll'):
        shutil.copy2(repos / 'FMEngineTest' / 'build' / 'bin' / 'Release' / f, run / f)

    slots, opens, patches, total_ms = [], {}, [], 0
    for i, chip in enumerate(c['chip'] for c in cart['chips']):
        if chip not in TARGETS:
            sys.exit(f'{chip} の試験用パッチが無い（targets.py）')
        patch = TARGETS[chip][0]
        pj = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))
        clock = next(c['clock'] for c in cart['chips'] if c['chip'] == chip)
        if pj['chips'][chip]['clock'] != clock:
            sys.exit(f'{chip}: パッチの clock {pj["chips"][chip]["clock"]} がカートリッジの {clock} と違う。'
                     'FMEngineTest はこのチップを飛ばす')
        shutil.copy2(HERE / 'patches' / f'{patch}.json', run / 'patches' / f'{patch}.json')
        slots.append({'slot': i, 'cartridge': a.cartridge, 'chip': chip, 'cartridge_slot': a.cartridge_slot})
        opens[chip] = {'type': 'MSXGCA', 'slot': i}
        patches.append(f'patches/{patch}.json')
        s = notes.schedule(HERE / 'patches' / f'{patch}.json')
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
