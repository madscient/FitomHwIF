"""対照（エミュレータで鳴らした値）を作り、control/ に書く。

    py control.py RUN_DIR [--repos DIR]

RUN_DIR は作業用のディレクトリ（描画した WAV もここに残る。リポジトリの外に置く）。
--repos は FMEngineTest・FitomEmuIF と各エンジンのリポジトリが並ぶディレクトリ。省略すると、
このリポジトリの隣を見る。各リポジトリは Release で組んでおく。

経路は FMEngineTest → IHWPlugin → FitomEmuIF → エンジン で、オフライン描画（音は出さない）。
FitomEmuIF はプロファイルの全エンジンを足して描画するので、エンジンとチップの組ごとにプロファイルを分ける。
"""
import argparse, hashlib, json, shutil, subprocess, sys
from pathlib import Path
from targets import TARGETS, RATE, patch_chip
import notes

HERE = Path(__file__).resolve().parent

# 組んだ物の置き場（各リポジトリのビルドの既定の出力先）
BINARIES = {
    'FMEngineTest.exe': ('FMEngineTest', 'build/bin/Release/FMEngineTest.exe'),
    'rtaudio.dll': ('FMEngineTest', 'build/bin/Release/rtaudio.dll'),
    'FitomEmuIF.dll': ('FitomEmuIF', 'build/Release/FitomEmuIF.dll'),
    'YMFMEngine.dll': ('YMEngine', 'build/bin/Release/YMFMEngine.dll'),
    'NukedEngineApi.dll': ('NukedEngine', 'build/bin/Release/NukedEngineApi.dll'),
    'FmGenEngine.dll': ('FMgenEngine', 'build/bin/Release/FmGenEngine.dll'),
    'DSAemuEngine.dll': ('DSAemuEngine', 'build/bin/Release/DSAemuEngine.dll'),
    'Y8960emuEngine.dll': ('Y8960emu', 'build/bin/Release/Y8960emuEngine.dll'),
}


def git(repo, *args):
    return subprocess.run(['git', '-C', str(repo), *args], capture_output=True, text=True, check=True).stdout.strip()


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('run_dir')
    ap.add_argument('--repos', default=str(HERE.parents[2]))
    a = ap.parse_args()
    run, repos = Path(a.run_dir), Path(a.repos)
    for d in ('patches', 'profiles', 'out'):
        (run / d).mkdir(parents=True, exist_ok=True)

    record = []
    for name, (repo, rel) in BINARIES.items():
        src = repos / repo / rel
        shutil.copy2(src, run / name)
        h = hashlib.sha256(src.read_bytes()).hexdigest()[:16]
        dirty = ' (作業ツリーに変更あり)' if git(repos / repo, 'status', '--porcelain') else ''
        record.append(f'{name}\t{repo} {git(repos / repo, "rev-parse", "--short", "HEAD")}{dirty}\tsha256 {h}')

    suite, jobs = [], []
    for target, (patch, _, engines) in TARGETS.items():
        chip = patch_chip(target)
        shutil.copy2(HERE / 'patches' / f'{patch}.json', run / 'patches' / f'{patch}.json')
        clock = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))['chips'][chip]['clock']
        for eng in engines:
            prof = {'sample_rate': RATE, 'buffer_frames': 512, 'audio_api': 'auto', 'audio_device': '',
                    'engines': [{'dll': eng, 'chips': [{'chip': chip, 'clock': clock, 'pan': 0}]}]}
            pp = f'profiles/{eng}_{target}.json'
            (run / pp).write_text(json.dumps(prof, indent=1), encoding='utf-8')
            wav = f'out/{eng}_{target}.wav'
            suite.append({'plugin': 'FitomEmuIF.dll', 'profile': pp,
                          'open': {chip: {'type': 'FMHWIF', 'engine': eng, 'chip': chip, 'index': 0}},
                          'sample_rate': RATE, 'output_wav': wav, 'patches': [f'patches/{patch}.json']})
            jobs.append((patch, f'{eng}_{target}', wav))
    (run / 'suite_control.json').write_text(json.dumps({'test_suite': suite}, indent=1), encoding='utf-8')

    log = subprocess.run([str(run / 'FMEngineTest.exe'), 'suite_control.json'], cwd=run,
                         capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=600)
    (run / 'control.log').write_text(log.stdout + log.stderr, encoding='utf-8')
    last = (log.stdout.strip().splitlines() or [''])[-1]
    print(last)
    if log.returncode != 0 or ' 0 failed, 0 skipped' not in last:
        sys.exit('描画に失敗したエントリがある。RUN_DIR/control.log を見る')

    out = HERE / 'control'
    out.mkdir(exist_ok=True)
    for patch, name, wav in jobs:
        notes.write_envelope(run / wav, out / f'{name}.env.json')
        x, rate = notes.read_wav(run / wav)
        env = notes.load_ref(out / f'{name}.env.json')
        rows, _ = notes.measure(x, rate, notes.schedule(HERE / 'patches' / f'{patch}.json'), False, env)
        for r in rows:
            r['file'] = name
        notes.write_csv(out / f'{name}.csv', rows)
        print(name, len(rows), 'slots')
    (out / 'binaries.txt').write_text('\n'.join(record) + '\n', encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
