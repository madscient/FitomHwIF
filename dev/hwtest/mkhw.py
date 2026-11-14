"""実機（MSXGCA、SPFM FM の塔）で鳴らすためのプロファイルとテストスイートを RUN_DIR に作る。走らせはしない。

    py mkhw.py RUN_DIR --port COMn --cartridge NAME [--chip CHIP ...] [--test NAME] [--cartridge-slot 1] [--repos DIR]
               [--no-slot-detect] [--pcm-catalog CATALOG]
    py mkhw.py RUN_DIR --port COMn --interface SPFM_TOWER --chip CHIP [--repos DIR]
    py mkhw.py RUN_DIR --port COMn --interface SPFM_LIGHT --module NAME [--chip CHIP] [--module-clock HZ]
               [--light-slot 0] [--test NAME] [--repos DIR]

SPFM_LIGHT（SPFM Light の台）は、スロットに挿したモジュールを rebirth_modules.json の name で書く（--module）。差し替えて
載せたチップは --chip（定義の alternatives のどれか）、オシレータが定義の clock と違うときは --module-clock。プロファイルの
slots[] に module・chip・module_clock を書く。装置のクロックは、モジュールのクロックをチップの clock_divider で割った値。
対照のエンジンが持たないチップ（OPN3・OPN2L・OPN2C、RE1-89XX の SSG・EPSG）は、レジスタが互換のチップのパッチで鳴らす
（targets.py の HW_PATCH_CHIP）。先頭の空きの延長は使わない。台は FMEngineTest が終わってもチップを止めないので、録音の前に
台を開いてリセットするだけのスイート suite_reset_<NAME>.json（プロファイル hw_<NAME>_reset.json、パッチ patches/reset.json）も作る。

SPFM_TOWER（SPFM FM の塔）は、チップとクロックが基板で決まっている（TOWER_CHIPS）。--chip で OPNA・OPM・OPNB の
どれか 1 つを選ぶ。カートリッジ定義と先頭の空きの延長は使わない。以下の MSXGCA の説明のうち、プロファイルと Open の
JSON の作り方と実行物の素性は塔にも当てはまる。

鳴らすパッチは、チップ名と装置のクロックが合う試験を targets.py から選ぶ（塔の OPM は 4MHz なので OPM4M、SFG と
Y8960 の OPM は OPM）。合う試験が 2 つ以上あるとき（MoonSound の OPL4 は FM の OPL4 と AWM の OPL4AWM）は止まるので、
--test で選ぶ。選んだ試験の名前を最後に出す。notes.py・compare.py にはその名前のパッチと対照を渡す。

NAME は msxgca_cartridges.json の name（MSE+FM-PAC、MSE+FS-CA1、MSE+MoonSound など）。
鳴らすチップは 1 回に 1 つ（notes.py は 1 つのパッチの区間を測る）。省くと、MSE のもの（名前が MSE/ で始まる）を
除いたチップ。MSE 単体では、パッチのあるチップ。それが 2 つ以上あれば止まるので、--chip で選ぶ。
--chip には、チップの名前（MSE/OPLL など）か、カートリッジに 1 つしかない種類（OPLL など）を書く。
カートリッジは 1 回に 1 本。--port は必須（省くと fitom_hw.dll が VID:PID で MGA を探して電源を入れる）。
RUN_DIR に fitom_hw.dll と隣のファイル、FMEngineTest.exe、パッチ、hw_<NAME>.json（プロファイル）、
suite_hw_<NAME>.json を置く。スイートはリアルタイム再生（fitom_hw.dll はオフライン描画を持たない）。
FM-PAC・FS-CA1・Y8960 のチップには、先頭の空き（lead）を 3000ms に延ばしたパッチを書く（--lead-ms で変える）。

--pcm-catalog は、プラグインが HWPlugin_Init でチップの RAM に像を書く試験（targets.py の HW_MEMORY。Y8950 の ADPCM）に
要る PCM カタログ。カタログと、そこに書いてある像を RUN_DIR/pcm/ に写し、プロファイルの pcm_catalog に書く。像の sha256 を
binaries.txt に書く。ほかの試験には付けない（付けると止まる）。

--no-slot-detect は、RUN_DIR に写したカートリッジ定義で、そのカートリッジの slot_detect を false にする。プラグインは
初期化で SCHK を送り、カートリッジが挿入の検出に答えなければ失敗する（MSE を除くカートリッジ）。答えないカートリッジを
試すときに付ける。プリセットは変えない。binaries.txt に書く。

HWPlugin_Open の JSON には port を書かず、インターフェースの番号で開く（プロファイルに 1 つだけ置く）。
Open の port は、コントローラが返すポート名と文字列で比べるので、表記が違うと開けないため。

写す実行物の素性を RUN_DIR/binaries.txt に書き、画面にも出す（元のリポジトリと HEAD、入力に未コミットの変更が
あるか、sha256 の頭 16 桁、更新日時）。録音の道具（openMSX_Y8960 の tones-mga.ps1）は写さず、素性だけを書く。
fitom_hw.dll と FMEngineTest.exe が、組むときの入力（INPUTS）のどれかより古ければ止まる。DLL の隣の
msxgca_cartridges.json・chip_waits.json がリポジトリのものと違っても止まる。組み直しても止まるときは
（入力に、その実行物を組み直させないファイルが入っている）、--allow-stale で通して INPUTS を直す。
"""
import argparse, datetime, hashlib, json, shutil, subprocess, sys
from pathlib import Path
from targets import TARGETS, HW_PATCH_CHIP, HW_MEMORY, patch_chip
import notes

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

# 電源を入れてから音が出口に届くまでの間を、プラグインは待たない。先頭の空き (lead) を延ばして吸収する。
# FM-PAC は約 1.5 秒、FS-CA1 は約 2.2 秒 (この間は約 49dB 絞られる。書き込みは届く)
# AudioWave は FS-CA1 の互換で、同じ間があるかは確かめていない。同じだけ延ばしておく
LEAD_MS = {'FM-PAC/OPLL': 3000, 'FS-CA1/Y8950': 3000, 'AudioWave/Y8950': 3000}
# カートリッジのチップ (MSE のものを除く) すべてに延ばすもの。Y8960 は電源を入れると Flash から SRAM へ BIOS を写し、
# その間に書いたものが届くかは確かめていない (MGA は /WAIT を見ない)
LEAD_MS_CARTRIDGE = {'Y8960': 3000, 'MSE+Y8960': 3000}

# SPFM FM の塔のチップ -> (FITOM のスロット, クロック)。fitom_hw.dll の hw::kSpfmTowerChips（include/SPFMController.hpp）の写し
TOWER_CHIPS = {'OPNA': (0, 8000000), 'OPM': (1, 4000000), 'OPNB': (2, 8000000)}

# 実行物を組むときの入力（リポジトリの中のパスの頭）。その実行物を組み直させるファイルだけを書く。
# 組み直させないファイル（文書、試験、FMEngineTest の src/patches/）を入れると、組み直しても実行物の日時が
# 進まず、検査が止まり続ける
INPUTS = {
    'fitom_hw.dll': ['src/', 'include/', 'plugin_sdk/', 'CMakeLists.txt'],
    'FMEngineTest.exe': ['src/main.cpp', 'include/', 'third_party/', 'cmake/', 'CMakeLists.txt'],
}
# DLL の隣に置く定義。リポジトリのものと違えば止め、RUN_DIR に写す
CATALOGS = ('msxgca_cartridges.json', 'rebirth_modules.json', 'chip_waits.json')
RECORDER = ('openMSX_Y8960', 'doc/fork/y8960/level/tones-mga.ps1')


def git(repo, *args):
    return subprocess.run(['git', '-C', str(repo), *args], capture_output=True, text=True, encoding='utf-8',
                          check=True).stdout


def stamp(path):
    return datetime.datetime.fromtimestamp(path.stat().st_mtime).strftime('%Y-%m-%d %H:%M:%S')


def provenance(name, path, repo, paths):
    """1 行の記録。repo が None なら、リポジトリで組んだ物ではない（vcpkg の依存）"""
    h = hashlib.sha256(path.read_bytes()).hexdigest()[:16]
    if repo is None:
        src = '依存（リポジトリの外）'
    else:
        head = git(repo, 'rev-parse', '--short', 'HEAD').strip()
        dirty = ' (入力に未コミットの変更あり)' if git(repo, 'status', '--porcelain', '--', *paths).strip() else ''
        src = f'{repo.name} {head}{dirty}'
    return f'{name}\t{src}\tsha256 {h}\t{stamp(path)}'


def newest_input(repo, prefixes):
    """入力のうち、更新日時がいちばん新しいファイル（追跡していない新しいファイルも含める）"""
    names = git(repo, 'ls-files', '-z', '--', *prefixes).split('\0')
    names += git(repo, 'ls-files', '-z', '--others', '--exclude-standard', '--', *prefixes).split('\0')
    files = [repo / n for n in names if n and (repo / n).is_file()]
    return max(files, key=lambda f: f.stat().st_mtime)


def check_fresh(binary, repo, prefixes):
    """入力のどれかより古ければ、その理由を返す。新しければ None"""
    f = newest_input(repo, prefixes)
    if f.stat().st_mtime > binary.stat().st_mtime:
        return (f'{binary} （{stamp(binary)}）が、入力の {f.relative_to(repo).as_posix()} （{stamp(f)}）より古い。'
                f'{repo.name} を Release で組み直す')
    return None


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


def pick_target(chip, clock, test=None):
    """パッチのチップ名が chip で、クロックが装置と合う試験の名前。FMEngineTest はクロックが HWPlugin_GetClock と
    違うチップを飛ばすので、合うものが無ければ止める。合うものが 2 つ以上なら（OPL4 の FM と AWM）、test で選ばせる"""
    clocks = {}
    for t, (patch, _, _) in TARGETS.items():
        if patch_chip(t) != chip:
            continue
        pj = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))
        clocks[t] = pj['chips'][chip]['clock']
    if not clocks:
        sys.exit(f'{chip} の試験用パッチが無い（targets.py）')
    hits = [t for t, k in clocks.items() if k == clock]
    if test is not None:
        if test not in hits:
            sys.exit(f'--test {test} は {chip}（clock {clock}）の試験ではない（{"・".join(hits) or "無い"}）')
        return test
    if len(hits) == 1:
        return hits[0]
    if hits:
        sys.exit(f'{chip} の試験が 2 つ以上ある（{"・".join(hits)}）。--test で選ぶ')
    sys.exit(f'{chip}: 装置の clock {clock} に合うパッチが無い（' +
             '、'.join(f'{t} は {k}' for t, k in clocks.items()) + '）。FMEngineTest はこのチップを飛ばす')


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    sys.stderr.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('run_dir')
    ap.add_argument('--port', required=True)
    ap.add_argument('--interface', default='MSXGCA', choices=['MSXGCA', 'SPFM_TOWER', 'SPFM_LIGHT'])
    ap.add_argument('--cartridge')
    ap.add_argument('--module', help='SPFM_LIGHT のスロットに挿したモジュール（rebirth_modules.json の name）')
    ap.add_argument('--module-clock', type=int, help='モジュールのオシレータ [Hz]。定義の clock と違うときに書く')
    ap.add_argument('--light-slot', type=int, default=0, choices=[0, 1], help='SPFM_LIGHT のスロット')
    ap.add_argument('--chip', action='append', default=[])
    ap.add_argument('--cartridge-slot', type=int, default=1)
    ap.add_argument('--test', help='チップに試験が 2 つ以上あるとき（OPL4 の FM と AWM）に選ぶ試験の名前（targets.py）')
    ap.add_argument('--repos', default=str(HERE.parents[2]))
    ap.add_argument('--lead-ms', type=int, default=None,
                    help='パッチの先頭の空き (lead、ch 99) の長さ [ms]。省略時は LEAD_MS、無ければパッチのまま')
    ap.add_argument('--plugin-dir', default=str(ROOT / 'build' / 'Release'))
    ap.add_argument('--no-slot-detect', action='store_true',
                    help='RUN_DIR に写したカートリッジ定義で、このカートリッジの slot_detect を false にする（SCHK を送らない）')
    ap.add_argument('--pcm-catalog', help='像を RAM に書く試験（targets.py の HW_MEMORY）の PCM カタログ')
    ap.add_argument('--allow-stale', action='store_true',
                    help='入力より古い実行物があっても止めない（警告を出し、binaries.txt に書く）')
    a = ap.parse_args()
    run, plugin_dir, repos = Path(a.run_dir), Path(a.plugin_dir), Path(a.repos)

    cart = None
    if a.interface != 'SPFM_LIGHT' and (a.module or a.module_clock):
        sys.exit('--module と --module-clock は SPFM_LIGHT だけで使う')
    if a.interface != 'MSXGCA' and a.no_slot_detect:
        sys.exit('--no-slot-detect は MSXGCA だけで使う')
    if a.interface == 'SPFM_LIGHT':
        if a.cartridge or not a.module:
            sys.exit('SPFM_LIGHT では --module が要る（--cartridge は使わない）')
        defs = json.loads((plugin_dir / 'rebirth_modules.json').read_text(encoding='utf-8'))
        mod = next((m for m in defs['modules'] if m['name'] == a.module), None)
        if mod is None:
            sys.exit(f'{a.module} は {plugin_dir / "rebirth_modules.json"} に無い')
        if len(mod['chips']) != 1 or len(a.chip) > 1:
            sys.exit('鳴らすチップは 1 回に 1 つ。チップが 2 つ以上のモジュールは扱っていない')
        mc = mod['chips'][0]
        hw_chip = a.chip[0] if a.chip else mc['chip']
        if hw_chip not in [mc['chip']] + mc.get('alternatives', []):
            sys.exit(f'{a.module} に {hw_chip} は載らない（{"・".join([mc["chip"]] + mc.get("alternatives", []))}）')
        slot = {'slot': a.light_slot, 'module': a.module}
        if hw_chip != mc['chip']:
            slot['chip'] = hw_chip
        if a.module_clock:
            slot['module_clock'] = a.module_clock
        chips = [{'chip': HW_PATCH_CHIP.get(hw_chip, hw_chip), 'hw_chip': hw_chip, 'light_slot': slot,
                  'clock': (a.module_clock or mod['clock']) // mc.get('clock_divider', 1)}]
    elif a.interface == 'SPFM_TOWER':
        if a.cartridge:
            sys.exit('SPFM_TOWER では --cartridge を使わない（チップは基板で決まっている）')
        if len(a.chip) != 1 or a.chip[0] not in TOWER_CHIPS:
            sys.exit(f'SPFM_TOWER では --chip で {"・".join(TOWER_CHIPS)} のどれか 1 つを選ぶ')
        slot_no, clock = TOWER_CHIPS[a.chip[0]]
        chips = [{'chip': a.chip[0], 'clock': clock, 'tower_slot': slot_no}]
    else:
        if not a.cartridge:
            sys.exit('MSXGCA では --cartridge が要る')
        defs = json.loads((plugin_dir / 'msxgca_cartridges.json').read_text(encoding='utf-8'))
        cart = next((c for c in defs['cartridges'] if c['name'] == a.cartridge), None)
        if cart is None:
            sys.exit(f'{a.cartridge} は {plugin_dir / "msxgca_cartridges.json"} に無い')
        if a.chip:
            chips = [find_chip(cart, k) for k in a.chip]
        else:
            chips = [c for c in cart['chips'] if not chip_name(c).startswith('MSE/')]
            if not chips:
                chips = [c for c in cart['chips'] if c['chip'] in {patch_chip(t) for t in TARGETS}]
    if len(chips) != 1:
        sys.exit(f'鳴らすチップは 1 回に 1 つ（{", ".join(chip_name(c) for c in chips) or "無い"}）。--chip で選ぶ')

    fmt = repos / 'FMEngineTest'
    fmt_bin = fmt / 'build' / 'bin' / 'Release'
    stale = [r for r in (check_fresh(plugin_dir / 'fitom_hw.dll', ROOT, INPUTS['fitom_hw.dll']),
                         check_fresh(fmt_bin / 'FMEngineTest.exe', fmt, INPUTS['FMEngineTest.exe'])) if r]
    for f in CATALOGS:
        if (plugin_dir / f).read_bytes() != (ROOT / f).read_bytes():
            stale.append(f'{plugin_dir / f} がリポジトリの {f} と違う。このリポジトリを Release で組み直す')
    for s in stale:
        print(('警告：' if a.allow_stale else '') + s, file=sys.stderr)
    if stale and not a.allow_stale:
        sys.exit('古い実行物がある。組み直すか、--allow-stale で通す')

    (run / 'patches').mkdir(parents=True, exist_ok=True)
    record = []
    for f in sorted(plugin_dir.glob('*.dll')):
        shutil.copy2(f, run / f.name)
        own = f.name == 'fitom_hw.dll'
        record.append(provenance(f.name, f, ROOT if own else None, INPUTS['fitom_hw.dll']))
    for f in CATALOGS:
        shutil.copy2(plugin_dir / f, run / f)
        record.append(provenance(f, plugin_dir / f, ROOT, [f]))
    if a.no_slot_detect:
        # 挿入の検出 (SCHK) に答えないカートリッジを試すため。プリセットは変えず、RUN_DIR の写しだけを変える
        dj = json.loads((run / 'msxgca_cartridges.json').read_text(encoding='utf-8'))
        next(c for c in dj['cartridges'] if c['name'] == a.cartridge)['slot_detect'] = False
        (run / 'msxgca_cartridges.json').write_text(json.dumps(dj, indent=2, ensure_ascii=False) + '\n',
                                                    encoding='utf-8', newline='\n')
        record.append(f'# --no-slot-detect：RUN_DIR の msxgca_cartridges.json で {a.cartridge} の slot_detect を false にした')
    for f in ('FMEngineTest.exe', 'rtaudio.dll'):
        shutil.copy2(fmt_bin / f, run / f)
        own = f == 'FMEngineTest.exe'
        record.append(provenance(f, fmt_bin / f, fmt if own else None, INPUTS['FMEngineTest.exe']))
    rec = repos / RECORDER[0] / RECORDER[1]
    if rec.is_file():
        record.append(provenance(f'{rec.name}（写さない）', rec, repos / RECORDER[0], [RECORDER[1]]))
    else:
        record.append(f'{rec.name}\t無い（{rec}）')
    if stale:
        record += ['# --allow-stale で通した：'] + [f'# {s}' for s in stale]
    (run / 'binaries.txt').write_text('\n'.join(record) + '\n', encoding='utf-8', newline='\n')

    slots, opens, patches, targets, total_ms = [], {}, [], [], 0
    for i, c in enumerate(chips):
        chip = c['chip']
        target = pick_target(chip, chip_clock(cart, c) if cart else c['clock'], a.test)
        targets.append(target)
        patch = TARGETS[target][0]
        pj = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))
        dst = run / 'patches' / f'{patch}.json'
        lead_ms = a.lead_ms
        if lead_ms is None and cart:
            lead_ms = LEAD_MS.get(chip_name(c))
            if lead_ms is None and not chip_name(c).startswith('MSE/'):
                lead_ms = LEAD_MS_CARTRIDGE.get(cart['name'])
        if lead_ms is None:
            shutil.copy2(HERE / 'patches' / f'{patch}.json', dst)
        else:
            lead = [ch for ch in pj['chips'][chip]['channels'] if ch['ch'] == 99]
            if len(lead) != 1:
                sys.exit(f'{patch}.json に lead (ch 99) が 1 つだけ無い')
            lead[0]['note_ms'] = lead_ms
            dst.write_text(json.dumps(pj, indent=2, ensure_ascii=False), encoding='utf-8')
        if cart:
            slots.append({'slot': i, 'cartridge': a.cartridge, 'chip': chip_name(c),
                          'cartridge_slot': a.cartridge_slot})
            opens[chip] = {'type': 'MSXGCA', 'slot': i}
        elif a.interface == 'SPFM_LIGHT':
            opens[chip] = {'type': 'SPFM_LIGHT', 'slot': c['light_slot']['slot']}
        else:
            opens[chip] = {'type': 'SPFM_TOWER', 'slot': c['tower_slot']}
        patches.append(f'patches/{patch}.json')
        s = notes.schedule(run / 'patches' / f'{patch}.json')
        total_ms += s[-1]['t_on'] + s[-1]['note'] + s[-1]['rest']

    keys = sorted({k for t in targets for k in HW_MEMORY.get(t, [])})
    pcm = None
    if keys and not a.pcm_catalog:
        sys.exit(f'{"・".join(targets)} は像を RAM に書く試験。--pcm-catalog が要る（カタログのキー {"・".join(keys)}）')
    if a.pcm_catalog and not keys:
        sys.exit(f'--pcm-catalog は像を RAM に書く試験（targets.py の HW_MEMORY）だけで使う（{"・".join(targets)}）')
    if keys:
        src = Path(a.pcm_catalog)
        images = json.loads(src.read_text(encoding='utf-8'))['images']
        missing = [k for k in keys if k not in images]
        if missing:
            sys.exit(f'{src} にキー {"・".join(missing)} が無い')
        (run / 'pcm').mkdir(exist_ok=True)
        copied = {}
        for k in keys:
            img = Path(images[k])
            img = img if img.is_absolute() else src.parent / img
            shutil.copy2(img, run / 'pcm' / img.name)
            copied[k] = img.name
            line = f'{k}（PCM カタログ）\t{img.name}\tsha256 {hashlib.sha256(img.read_bytes()).hexdigest()[:16]}'
            record.append(line)
            with open(run / 'binaries.txt', 'a', encoding='utf-8', newline='\n') as f:
                f.write(line + '\n')
        (run / 'pcm' / src.name).write_text(json.dumps({'images': copied}, indent=2) + '\n', encoding='utf-8')
        pcm = f'pcm/{src.name}'

    if cart:
        safe = a.cartridge.replace('+', 'P')
        profile = {'interfaces': [{'type': 'MSXGCA', 'port': a.port, 'slots': slots}]}
    elif a.interface == 'SPFM_LIGHT':
        safe = f'SPFM_LIGHT_{chips[0]["hw_chip"]}'
        profile = {'interfaces': [{'type': 'SPFM_LIGHT', 'port': a.port, 'slots': [chips[0]['light_slot']]}]}
    else:
        safe = f'SPFM_TOWER_{chips[0]["chip"]}'
        profile = {'interfaces': [{'type': 'SPFM_TOWER', 'port': a.port}]}
    if pcm:
        profile = {'pcm_catalog': pcm, **profile}
    (run / f'hw_{safe}.json').write_text(json.dumps(profile, indent=2), encoding='utf-8')
    suite = {'test_suite': [{'plugin': 'fitom_hw.dll', 'profile': f'hw_{safe}.json', 'open': opens,
                             'patches': patches}]}
    (run / f'suite_hw_{safe}.json').write_text(json.dumps(suite, indent=2), encoding='utf-8')
    print(f'作った：{run / f"hw_{safe}.json"}、{run / f"suite_hw_{safe}.json"}')
    if a.interface == 'SPFM_LIGHT':
        # 台は FMEngineTest が終わってもチップを止めない (鳴り続けた音が次の回の録音の頭に入る)。開けば FEh でリセットされるので、
        # lead だけを鳴らすスイートを、録音を始める前に走らせる。像の転送が要らないので pcm_catalog を外したプロファイルで開く
        pchip = chips[0]['chip']
        lead = {'ch': 99, '_comment': 'lead (silence)', 'key_on': [], 'key_off': [], 'note_ms': 200, 'rest_ms': 0}
        reset_patch = {'_comment': ['mkhw.py が作った。台を開いてチップをリセットするだけ（lead の無音を鳴らす）'],
                       'sample_rate': 48000,
                       'chips': {pchip: {'clock': pj['chips'][pchip]['clock'], 'init': [], 'channels': [lead]}}}
        (run / 'patches' / 'reset.json').write_text(json.dumps(reset_patch, indent=2, ensure_ascii=False), encoding='utf-8')
        reset_profile = {k: v for k, v in profile.items() if k != 'pcm_catalog'}
        (run / f'hw_{safe}_reset.json').write_text(json.dumps(reset_profile, indent=2), encoding='utf-8')
        reset_suite = {'test_suite': [{'plugin': 'fitom_hw.dll', 'profile': f'hw_{safe}_reset.json', 'open': opens,
                                       'patches': ['patches/reset.json']}]}
        (run / f'suite_reset_{safe}.json').write_text(json.dumps(reset_suite, indent=2), encoding='utf-8')
        print(f'録音を始める前に毎回（RUN_DIR で）：FMEngineTest.exe suite_reset_{safe}.json（台を開いてチップをリセットする）')
    print(f'素性（{run / "binaries.txt"}）：')
    for r in record:
        print('  ' + r)
    print(f'鳴らす時間は約 {total_ms / 1000:.1f} 秒（リアルタイム再生の眠りの誤差の分だけ延びる）')
    print(f'走らせる（RUN_DIR で）：FMEngineTest.exe suite_hw_{safe}.json')
    print(f'測る試験の名前（notes.py のパッチ patches/{TARGETS[targets[0]][0]}.json、compare.py の引数）：{targets[0]}')


if __name__ == '__main__':
    main()
