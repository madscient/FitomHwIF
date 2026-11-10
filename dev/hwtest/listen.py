"""実機の録音と対照（エミュレータ）を、耳で聞き比べられる WAV にする。

    py listen.py TAKE.wav --label MSE_OPLL_take1 [--chip OPLL] [--engine DSAemuEngine] [--out DIR] [--repos DIR]
                 [--pcm-catalog CATALOG]

--chip は試験の名前（targets.py）。メモリの像が要る試験（OPL4AWM）は --pcm-catalog も要る（control.py と同じ）。

DIR（既定 dev/hwtest/control_wav。git 非追跡）に書く：
  <エンジン>_<チップ>.wav          対照。FMEngineTest → FitomEmuIF → エンジンのオフライン描画（control.py と同じ経路）
  <label>.wav                      録音の再生部分だけを切り出したもの。利得は録ったまま
  AB_<label>_vs_<エンジン>.wav     区間ごとに「対照 → 実測」を並べたもの。実測の利得を対照に合わせ、全体を -6dBFS に揃える
  AB_<label>_vs_<エンジン>.txt     区間の一覧と、AB の WAV の中の時刻

利得は、音程のある区間の基音の大きさ（fnear_lvl）の差の中央値。compare.py が録音の利得を除くのと同じ考え方で、
音色の違いは揃えない。対照は 1 エンジンだけを描く（既定 DSAemuEngine）。FitomEmuIF.dll・エンジンの DLL・
FMEngineTest は、control.py と同じ場所（--repos の下の Release）にあること。
"""
import argparse, json, shutil, statistics, subprocess, sys, tempfile, wave
from pathlib import Path
import numpy as np
from control import BINARIES, emu_profile
from targets import TARGETS, RATE, patch_chip
import notes

HERE = Path(__file__).resolve().parent

PAD_BEFORE_MS = 100
PAD_AFTER_MS = 150
GAP_AB_MS = 300
GAP_SEGMENT_MS = 900
FADE_MS = 5
AB_PEAK_DBFS = -6.0
TRIM_BEFORE_MS = 1000
TRIM_AFTER_MS = 500
GAIN_MIN_SNR_DB = 20.0


def render(engine, target, repos, run, catalog=None):
    """対照を 1 エンジンだけ描いて、WAV のパスを返す。メモリの像が要る試験には catalog（PCM のカタログ）が要る"""
    patch = TARGETS[target][0]
    chip = patch_chip(target)
    clock = json.loads((HERE / 'patches' / f'{patch}.json').read_text(encoding='utf-8'))['chips'][chip]['clock']
    for d in ('patches', 'profiles', 'out'):
        (run / d).mkdir(parents=True, exist_ok=True)
    for name in ('FMEngineTest.exe', 'rtaudio.dll', 'FitomEmuIF.dll', f'{engine}.dll'):
        repo, rel = BINARIES[name]
        shutil.copy2(repos / repo / rel, run / name)
    shutil.copy2(HERE / 'patches' / f'{patch}.json', run / 'patches' / f'{patch}.json')
    prof = emu_profile(target, engine, clock, catalog)
    (run / 'profiles' / f'{engine}_{target}.json').write_text(json.dumps(prof, indent=1), encoding='utf-8')
    wav = f'out/{engine}_{target}.wav'
    suite = {'test_suite': [{'plugin': 'FitomEmuIF.dll', 'profile': f'profiles/{engine}_{target}.json',
                             'open': {chip: {'type': 'FMHWIF', 'engine': engine, 'chip': chip, 'index': 0}},
                             'sample_rate': RATE, 'output_wav': wav, 'patches': [f'patches/{patch}.json']}]}
    (run / 'suite.json').write_text(json.dumps(suite, indent=1), encoding='utf-8')
    log = subprocess.run([str(run / 'FMEngineTest.exe'), 'suite.json'], cwd=run, capture_output=True, text=True,
                         encoding='utf-8', errors='replace', timeout=600)
    last = (log.stdout.strip().splitlines() or [''])[-1]
    if log.returncode != 0 or ' 0 failed, 0 skipped' not in last:
        sys.exit(f'描画に失敗した。FMEngineTest の出力：\n{log.stdout}\n{log.stderr}')
    return run / wav


def write_wav(path, x, rate):
    pcm = np.clip(np.round(x * 32768.0), -32768, 32767).astype('<i2')
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


def number(row, key):
    try:
        return float(row[key])
    except (KeyError, ValueError, TypeError):
        return None


def gain_db(real_rows, ctl_rows):
    """実測 − 対照 の、基音の大きさの差の中央値 [dB]"""
    d = []
    for r, c in zip(real_rows, ctl_rows):
        if '~' in r['label']:  # 打楽器・雑音の注記にも Hz が入る。基音ではないので使わない
            continue
        lr, lc, snr = number(r, 'fnear_lvl'), number(c, 'fnear_lvl'), number(r, 'fnear_snr')
        if lr is None or lc is None or snr is None or snr < GAIN_MIN_SNR_DB:
            continue
        d.append(lr - lc)
    if not d:
        sys.exit('利得を決められる区間（音程があり、S/N が足りる）が無い')
    return statistics.median(d), len(d)


def clip(x, rate, on_ms, note_ms):
    a = max(int((on_ms - PAD_BEFORE_MS) * rate / 1000), 0)
    b = min(int((on_ms + note_ms + PAD_AFTER_MS) * rate / 1000), len(x))
    seg = x[a:b].copy()
    f = min(int(FADE_MS * rate / 1000), len(seg) // 2)
    if f > 0:
        w = np.ones(len(seg))
        w[:f] = np.linspace(0, 1, f)
        w[-f:] = np.linspace(1, 0, f)
        seg *= w[:, None]
    return seg


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('take')
    ap.add_argument('--label', required=True)
    ap.add_argument('--chip', default='OPLL')
    ap.add_argument('--engine', default='DSAemuEngine')
    ap.add_argument('--out', default=str(HERE / 'control_wav'))
    ap.add_argument('--repos', default=str(HERE.parents[2]))
    ap.add_argument('--pcm-catalog')
    a = ap.parse_args()
    out, repos = Path(a.out), Path(a.repos)
    if a.chip not in TARGETS:
        sys.exit(f'{a.chip} の試験用パッチが無い（targets.py）')
    if a.engine not in TARGETS[a.chip][2]:
        sys.exit(f'{a.engine} は {a.chip} の対照のエンジンではない（{", ".join(TARGETS[a.chip][2])}）')
    out.mkdir(parents=True, exist_ok=True)
    sched = notes.schedule(HERE / 'patches' / f'{TARGETS[a.chip][0]}.json')

    run = Path(tempfile.mkdtemp(prefix='fitomhw_listen_'))
    try:
        ctl_path = out / f'{a.engine}_{a.chip}.wav'
        shutil.copy2(render(a.engine, a.chip, repos, run, a.pcm_catalog), ctl_path)
    finally:
        shutil.rmtree(run, ignore_errors=True)

    ref = notes.load_ref(ctl_path)
    ctl, rate = notes.read_wav(ctl_path)
    real, rate_r = notes.read_wav(a.take)
    if rate != rate_r:
        sys.exit(f'標本化周波数が違う：対照 {rate}、録音 {rate_r}')
    ctl_rows, _ = notes.measure(ctl, rate, sched, False, ref)
    real_rows, shift = notes.measure(real, rate, sched, False, ref)
    g, n = gain_db(real_rows, ctl_rows)

    # 直流と、ゆっくりした揺れを除いてから切る（測るときと同じ。エンジンには直流を出すものがある）
    ctl_h, real_h = notes.highpass(ctl, rate), notes.highpass(real, rate)
    ab, lines, t = [], [], 0.0
    gap_ab = np.zeros((int(GAP_AB_MS * rate / 1000), 2))
    gap_seg = np.zeros((int(GAP_SEGMENT_MS * rate / 1000), 2))
    for s, rc, rr in zip(sched, ctl_rows, real_rows):
        if s['label'].startswith('lead') or rc.get('silent') or rr.get('silent'):
            continue
        ca = clip(ctl_h, rate, rc['t_on_ms'], s['note'])
        rb = clip(real_h, rate, rr['t_on_ms'], s['note']) * 10 ** (-g / 20)
        lines.append(f'{t:7.2f}s  対照   {s["label"]}')
        ab += [ca, gap_ab]
        t += (len(ca) + len(gap_ab)) / rate
        lines.append(f'{t:7.2f}s  実測')
        ab += [rb, gap_seg]
        t += (len(rb) + len(gap_seg)) / rate
    mix = np.concatenate(ab)
    peak = float(np.max(np.abs(mix)))
    k = 10 ** (AB_PEAK_DBFS / 20) / peak
    mix *= k
    stem = f'AB_{a.label}_vs_{a.engine}'
    write_wav(out / f'{stem}.wav', mix, rate)
    header = [f'実測：{a.label}（{a.take}）',
              f'対照：{a.engine}（{a.chip}）',
              f'各区間は「対照 → {GAP_AB_MS}ms の無音 → 実測 → {GAP_SEGMENT_MS}ms の無音」の順',
              f'実測の利得を {-g:+.1f}dB 動かして対照の基音の大きさに合わせた（{n} 区間の中央値）。全体を {AB_PEAK_DBFS:.0f}dBFS に揃えた（さらに {20 * np.log10(k):+.1f}dB）',
              '音色の違いは揃えていない', '']
    (out / f'{stem}.txt').write_text('\n'.join(header + lines) + '\n', encoding='utf-8')

    lead_on = next(r['t_on_ms'] for s, r in zip(sched, real_rows) if s['label'].startswith('lead'))
    end_ms = max(r['t_on_ms'] + s['note'] + s['rest'] for s, r in zip(sched, real_rows))
    a0 = max(int((lead_on - TRIM_BEFORE_MS) * rate / 1000), 0)
    b0 = min(int((end_ms + TRIM_AFTER_MS) * rate / 1000), len(real))
    write_wav(out / f'{a.label}.wav', real[a0:b0], rate)

    print(f'全体の位置 {shift:+.0f}ms、利得 {g:+.1f}dB（{n} 区間）、AB は {len(mix) / rate:.1f} 秒')
    for name in (ctl_path.name, f'{a.label}.wav', f'{stem}.wav', f'{stem}.txt'):
        print(out / name)


if __name__ == '__main__':
    main()
