"""OPZ のキーオンの方式・左右の出力・打ち直しの試験（mkopz.py のパッチ）を、鳴らした WAV から測り、仮説ごとの見込みと並べる。

    py opzkey.py PATCH.json WAV [WAV ...] [--offline]

PATCH は patches/opzkey.json（OPZ）か patches/opmkey.json（OPM の対照）。--offline はオフライン描画の WAV で、時刻表
どおりに切る。実機の録音では、最初と最後の目印（MARK1・MARK2）の音程の持続音を探し、その間隔から書き込み 1 件に
かかる時間を求めて、区間ごとの時刻を直す（timeline()）。リアルタイム再生では、区間の頭の約 60 件の書き込みの時間だけ
区間ごとに遅れが積もる（SPFM Light で 1 区間に約 44ms）。鳴らない区間が多いので、立ち上がりで追い直す形
（notes.py の --align）では途中で追えなくなる。

区間ごとに測るもの：
  L・R    発音の中ほどのスペクトルの、区間の音程の窓のピーク（目印の区間の大きさとの差、dB）。近くの床より TONE_DB
          以上高く、目印の大きさの REL_DB 以内なら鳴っているとみなす（sccmirror.py と同じ閾値）
  鍵の後  key_off の後（rest の頭 60ms と尻 40ms を除く）の、同じ音程の大きさの、発音の中ほどとの差。−20dB 以下か
          床から TONE_DB に届かなければ stop、−10dB 以上なら cont、その間は partial。D の群では測らない
  fpk     発音の中ほどの、100〜2000Hz で最大のピークの周波数。区間の音程に音が無く、fpk で同じ閾値を越えて鳴って
          いれば、発音の記号の頭に ~ を付け、fpk での L・R を記号にする（音程がずれて鳴った）
  dip     D の B の区間（打ち直し）だけ。区間の音程の付近だけを通した振幅の包絡（DIP_SMOOTH_MS の移動平均）の、
          打ち直しの見込みの −DIP_FROM_MS〜+DIP_TO_MS での最小と、その最小の 30〜10ms 前の中央値との差。−10dB 以下で
          DAMP、−6dB 以上で continuous。ダンプは 10ms ほどで 20dB 以上落ち、リリースが続くだけなら最小（打ち直しの
          瞬間）の直前との差は数 dB 以内なので、打ち直しの時刻の見込みが数十 ms ずれても分かれる（実機の録音で、見込みの
          誤差は 80ms ほど出た）。打ち直しの見込みの時刻は、A の立ち上がりから時刻表の差で進めた B の key_on。mkopz.py の
          AR 0Ch・RR 4 は、ymfm の OPM の描画で、150ms のリリースで約 8dB 下がり、無音からのアタックが約 120ms かかる値

見込みは、区間の書き込み（パッチの init・key_on・key_off）を、仮説ごとの模型に順に通して出す。模型が持つのは、
キーの状態、C2 の RR、20h・30h・08h・0Ah・15h の値だけ。
  ymfm    ymfm の ym2414 のとおり。08h の書き込みは CH を選び、その CH の E0h〜FFh をプリセット（書かれていなければ 0）に
          戻す。20h〜27h の bit6 は、08h で選んだ CH の書き込みのときだけキーオン・オフ。L は 30h の bit0、R は 20h の
          bit7 か 30h の bit0
  oyk     キーは OPM と同じ 08h（C2 は bit6）。出力は oykenkyu の記事：0Ah の bit2 と 15h の bit0 が両方 1 のとき、
          30h の bit0 が 1 なら L と R、0 なら 20h の bit7 で 0 は L・1 は R。それ以外の値では見込みを出さない（?）
  lle     nukeykt/YM2414-LLE（ダイショットから起こしたゲート単位の模型）のコードの読解。キーは OPM と同じ 08h。
          20h の bit6 は EG の割り込みの許可で、音に効かない。R は 20h の bit7 か mono、L は 20h の bit7 が 0 か mono。
          mono は 0Ah の bit2 と、30h の bit0（15h の bit0 が 1 のときに書いた値だけが残る）の両方。0Ah の bit2 が
          0 のときは、残っている 30h の bit1-0 を KC に足すので音程がずれる（~ を付けて見込む。ずれの量は見込まない）
  page    キーは OPM と同じ 08h。出力は Undocumented Sound Chips の表：20h の bit7 が R、bit6 が L（30h の bit0 は見ない）
  opm     YM2151 のデータシートのとおり（OPM の対照の見込み）。キーは 08h、20h の bit7 が R・bit6 が L
D の B の区間の dip の見込みは、ymfm と opm が continuous、lle が DAMP（キーオンで減衰量を 2560/4095 に置いてから
アタックする）、tweet（OPZ はキーオンのたびにゼロから立ち上がる、という X の投稿の観察）が DAMP。

見込みの記号：発音の間は LR・L・R・-（鳴らない）、鍵の後は stop・cont。合えば =、違えば x、見込みが無ければ ?。
WAV を複数渡すと、録音ごとに表を出し、最後に、区間ごとの記号が回ごとに違う区間を出す。
描画で確かめるときの道具（ymfm と YM2414-LLE を直接回す）は opzref/ にある（README の「OPZ のキーオン・出力・打ち直しの試験」）。
"""
import argparse, json, sys
from pathlib import Path
import numpy as np
import notes
import sccmirror

TONE_DB = sccmirror.TONE_DB
REL_DB = sccmirror.REL_DB
STOP_DB, CONT_DB = -20.0, -10.0
DAMP_DB, CONT_DIP_DB = -10.0, -6.0
# 打ち直しの落ち込みを探す包絡の平均の長さ。打ち直しで位相が 0 に戻ると、帯域を通した包絡に数 ms の細い切れ込みが
# 出る（実機の OPM の録音で、2ms の平均で −3.1dB）。ダンプの落ち込みは、元の水準から 20dB 以上下が約 30ms 続く（実機の
# OPZ の録音 1 回の包絡）
DIP_SMOOTH_MS = 5
HEAD_MS, TAIL_MS = 100, 50
OFF_HEAD_MS, OFF_TAIL_MS = 60, 40
RECHAIN_MS = 40   # 音程で見つけた位置と、立ち上がりで詰めた位置の差の上限
SEARCH_BACK_MS, SEARCH_AHEAD_MS = 300, 600   # 音程で追い直すときに探す幅（見込みの前・後）
DIP_FROM_MS, DIP_TO_MS = 60, 200   # 打ち直しの落ち込みを探す幅（見込みの前・後）。A の key_off は 150ms 前
SOUND_SLOT = 0x18   # mkopz.py の SOUND_OP（CH0 の C2）
HYPOTHESES = {'OPZ': ['ymfm', 'lle', 'oyk', 'page'], 'OPM': ['opm']}


class Model:
    """仮説ごとの、CH0 のキーと出力の模型"""

    def __init__(self, hyp):
        self.hyp = hyp
        self.reg = {0x08: 0, 0x0A: 0, 0x15: 0, 0x20: 0, 0x30: 0x01 if hyp == 'ymfm' else 0}
        self.key = False
        self.rr = 0x0F
        self.preset_rr = 0
        self.storing = False
        self.r30lo = 0      # lle：30h の bit1-0 は、15h の bit0 が 1 のときに書いた値だけが残る

    def write(self, reg, val):
        if reg == 0x08:
            self.reg[0x08] = val
            if self.hyp == 'ymfm':
                if (val & 7) == 0:
                    self.rr = self.preset_rr
            elif (val & 7) == 0:
                self.key = bool(val & 0x40)
        elif reg == 0x40 + SOUND_SLOT and val & 0x80:
            # ymfm は、40h〜5Fh の裏（bit7 = 1）を書いたオペレータの、次の E0h〜FFh の書き込みをプリセットとして覚える
            self.storing = True
        elif reg in (0x0A, 0x15, 0x30):
            self.reg[reg] = val
            if reg == 0x30 and self.reg[0x15] & 1:
                self.r30lo = val & 3
        elif reg == 0x20:
            self.reg[0x20] = val
            if self.hyp == 'ymfm' and (self.reg[0x08] & 7) == 0:
                self.key = bool(val & 0x40)
        elif reg == 0xE0 + SOUND_SLOT:
            self.rr = val & 0x0F
            if self.storing:
                self.preset_rr, self.storing = self.rr, False

    def outputs(self):
        """(L, R)。見込みが無ければ None"""
        r20, r30 = self.reg[0x20], self.reg[0x30]
        b7, b6, m = bool(r20 & 0x80), bool(r20 & 0x40), bool(r30 & 1)
        if self.hyp == 'ymfm':
            return m, b7 or m
        if self.hyp == 'oyk':
            if not (self.reg[0x0A] & 0x04 and self.reg[0x15] & 0x01):
                return None
            return (True, True) if m else (not b7, b7)
        if self.hyp == 'lle':
            mono = bool(self.reg[0x0A] & 0x04) and bool(self.r30lo & 1)
            return (not b7) or mono, b7 or mono
        return b6, b7

    def shifted(self):
        """lle：0Ah の bit2 が 0 のとき、残っている 30h の bit1-0 を KC に足すので、音程がずれる"""
        return self.hyp == 'lle' and not self.reg[0x0A] & 0x04 and self.r30lo != 0

    def sounding(self):
        if not self.key:
            return '-'
        o = self.outputs()
        if o is None:
            return '?'
        s = {(True, True): 'LR', (True, False): 'L', (False, True): 'R', (False, False): '-'}[o]
        return '~' + s if self.shifted() and s != '-' else s


def regs(lst):
    return [(int(r['reg'], 16), int(r['val'], 16)) for r in lst]


def predict(patch, hyp):
    """区間の名前 -> (発音の間, 鍵の後)"""
    j = json.loads(Path(patch).read_text(encoding='utf-8'))
    chip = next(iter(j['chips'].values()))
    names = {e['label']: e['name'] for e in j['_opzkey']}
    m = Model(hyp)
    for reg, val in regs(chip['init']):
        m.write(reg, val)
    out = {}
    for ch in chip['channels']:
        for reg, val in regs(ch['init']) + regs(ch['key_on']):
            m.write(reg, val)
        during = m.sounding()
        for reg, val in regs(ch['key_off']):
            m.write(reg, val)
        if during == '-':
            after = '-'
        else:
            after = 'cont' if m.key or m.rr == 0 else 'stop'
        if ch['_comment'] in names:
            out[names[ch['_comment']]] = (during, after)
    return out


def band_level(x, rate, a, b, f):
    seg = x[a:b]
    n = 1 << int(np.ceil(np.log2(len(seg) * 8)))
    s, df = sccmirror.power_spectrum(seg, rate, n)
    return sccmirror.level_snr(s, df, f)


def fpeak(x, rate, a, b):
    s, df = sccmirror.power_spectrum(x[a:b], rate, 1 << 16)
    lo, hi = int(100 / df), int(2000 / df)
    return (lo + int(np.argmax(s[lo:hi]))) * df


def envelope(m, rate, f, a, b, smooth_ms=2):
    """[a, b) の振幅の包絡（dB）。f の 1/1.6〜1.6 倍だけを通した解析信号の絶対値を、smooth_ms で移動平均する。
    複素数のまま平均しないのは、キーオンで位相が 0 に戻ると、飛んだ前後が打ち消し合って偽の落ち込みが出るため
    （ymfm の描画で、ダンプの無い打ち直しに −12dB の落ち込みが出た）"""
    seg = m[a:b]
    n = 1 << int(np.ceil(np.log2(len(seg))))
    spec = np.fft.fft(seg, n)
    fr = np.fft.fftfreq(n, 1 / rate)
    spec[(fr < f / 1.6) | (fr > f * 1.6)] = 0
    spec[fr > 0] *= 2
    env = np.abs(np.fft.ifft(spec))[:len(seg)]
    k = max(1, int(rate * smooth_ms / 1000))
    env = np.convolve(env, np.ones(k) / k, mode='same')
    return 20 * np.log10(env + 1e-12)


def timeline(patch, sched, w_ms):
    """区間ごとの (key_on を書き終えた時刻, key_off を書き終えた時刻)（ms。頭の空きの区間の始まりが 0）。
    FMEngineTest は init と key_on を書いてから note_ms を待ち、key_off を書いてから rest_ms を待つので、書き込みに
    かかる時間（1 件 w_ms）だけ時刻表から遅れていく"""
    chip = next(iter(json.loads(Path(patch).read_text(encoding='utf-8'))['chips'].values()))
    t, out = 0.0, []
    for s, ch in zip(sched, chip['channels']):
        on = t + w_ms * (len(ch.get('init', [])) + len(ch.get('key_on', [])))
        off = on + s['note'] + w_ms * len(ch.get('key_off', []))
        out.append((on, off))
        t = off + s['rest']
    return out


def locate(patch, sched, expect, x, rate, offline):
    """区間の名前 -> (key_on の時刻, key_off の時刻)（録音の中の ms）と、書き込み 1 件の時間（ms）。
    実機の録音では、MARK1 と MARK2 の音程の持続音を探し、その間隔から書き込み 1 件の時間を決める"""
    names = [next(e['name'] for e in expect if e['label'] == s['label']) if s['ch'] != 99 else None for s in sched]
    i1, i2 = names.index('MARK1'), names.index('MARK2')
    if offline:
        return {n: t for n, t in zip(names, timeline(patch, sched, 0.0)) if n}, 0.0, None
    first = sccmirror.find_first(x, rate, expect[0]['hz'])
    if first is None:
        return None, None, '最初の目印（MARK1）の音が見つからない'
    t0, t1 = timeline(patch, sched, 0.0), timeline(patch, sched, 1.0)
    d0 = t0[i2][0] - t0[i1][0]
    per_w = (t1[i2][0] - t1[i1][0]) - d0
    a = first + int((d0 - 200) * rate / 1000)
    second = sccmirror.find_first(x[a:], rate, expect[-1]['hz'])
    if second is None:
        return None, None, '最後の目印（MARK2）の音が見つからない'
    gap = (a + second - first) * 1000 / rate
    w = (gap - d0) / per_w
    tl = timeline(patch, sched, w)
    shift = first * 1000 / rate - tl[i1][0]
    # 遅れには区間ごとの眠りの誤差と再生の引っかかりも入り、書き込みの数に比例する分だけでは外れる（実機の録音で、
    # D1B で 45ms、OPM の P26 の後で 250ms）。区間の音程が「無い → 有る」に変わる位置で追い直し、立ち上がりで詰める。
    # 追い直せない区間（鳴らない・音程がずれた）は、直前に追い直せた区間との差で進める。打ち直しの B は追い直さない
    # （A と同じ音程が鳴り続け、ダンプがあると落ち込んだ後の立ち上がりを拾う。A からの差で進める）
    hz = {e['name']: e['hz'] for e in expect}
    out, local = {}, 0.0
    for n, (on, off) in zip(names, tl):
        if not n:
            continue
        est = on + shift + local
        if not (n.startswith('D') and n.endswith('B')):
            tp = pitch_onset(x, rate, hz[n], est)
            if tp is not None:
                o = notes.rise_onset(x, rate, int(tp * rate / 1000))
                if o is not None and abs(o[0] * 1000 / rate - tp) <= RECHAIN_MS:
                    tp = o[0] * 1000 / rate
                est = tp
                local = est - (on + shift)
        out[n] = (est, est + (off - on))
    return out, w, None


def pitch_onset(x, rate, f, est):
    """est（ms）の −SEARCH_BACK_MS〜+SEARCH_AHEAD_MS で、音程 f が「無い」枠の後に初めて「有る」枠の位置（ms）。
    有るは近くの床より TONE_DB 以上、無いは TONE_DB − 6dB 未満。見つからなければ None"""
    fr, hop = int(0.04 * rate), int(0.005 * rate)
    a0 = int((est - SEARCH_BACK_MS) * rate / 1000)
    a1 = int((est + SEARCH_AHEAD_MS) * rate / 1000)
    absent = False
    for a in range(max(a0, 0), min(a1, len(x) - fr), hop):
        s, df = sccmirror.power_spectrum(x[a:a + fr], rate, 1 << 13)
        snr = sccmirror.level_snr(s, df, f)[1]
        if snr < TONE_DB - 6:
            absent = True
        elif snr >= TONE_DB and absent:
            return (a + fr / 2) * 1000 / rate
    return None


def judge_wav(patch, wav, offline):
    j = json.loads(Path(patch).read_text(encoding='utf-8'))
    expect = j['_opzkey']
    sched = notes.schedule(patch)
    x, rate = notes.read_wav(wav)
    x = notes.highpass(x, rate)
    times, w, why = locate(patch, sched, expect, x, rate, offline)
    if why:
        return None, why, None
    ms = rate / 1000
    mono = x.mean(axis=1)

    meas = {}
    for e in expect:
        s = next(s for s in sched if s['label'] == e['label'])
        on, off_t = times[e['name']]
        a, b = int((on + HEAD_MS) * ms), int((on + s['note'] - TAIL_MS) * ms)
        if a < 0 or b > len(x) or b - a < rate // 10:
            continue
        L = band_level(x[:, 0], rate, a, b, e['hz'])
        R = band_level(x[:, 1], rate, a, b, e['hz'])
        M = band_level(mono, rate, a, b, e['hz'])
        c, d = int((off_t + OFF_HEAD_MS) * ms), int((off_t + s['rest'] - OFF_TAIL_MS) * ms)
        off = band_level(mono, rate, c, d, e['hz']) if d - c >= rate // 20 and d <= len(x) else None
        fpk = fpeak(x, rate, a, b)
        Lf, Rf = band_level(x[:, 0], rate, a, b, fpk), band_level(x[:, 1], rate, a, b, fpk)
        meas[e['name']] = dict(on=on, L=L, R=R, M=M, off=off, fpk=fpk, Lf=Lf, Rf=Rf, s=s, e=e)

    marks = [meas[e['name']] for e in expect if e['group'] == 'MARK' and e['name'] in meas]
    marks = [mk for mk in marks if mk['L'][1] >= TONE_DB or mk['R'][1] >= TONE_DB]
    if not marks:
        return None, '目印（MARK1・MARK2）が鳴っていない', w
    ref_lv = [max(mk[c][0] for mk in marks) for c in ('L', 'R')]

    out = []
    for e in expect:
        mm = meas.get(e['name'])
        if mm is None:
            out.append(dict(name=e['name'], group=e['group'], missing=True))
            continue
        pattern = {(True, True): 'LR', (True, False): 'L', (False, True): 'R', (False, False): '-'}
        on_c = [mm[c][1] >= TONE_DB and mm[c][0] >= ref_lv[i] - REL_DB for i, c in enumerate(('L', 'R'))]
        during = pattern[tuple(on_c)]
        if during == '-' and abs(mm['fpk'] / e['hz'] - 1) >= sccmirror.TOL * 2:
            # 区間の音程には無いが、別の音程で鳴っている（30h の下位 2bit で KC がずれたとき）
            on_f = [mm[c][1] >= TONE_DB and mm[c][0] >= ref_lv[i] - REL_DB for i, c in enumerate(('Lf', 'Rf'))]
            if any(on_f):
                during = '~' + pattern[tuple(on_f)]
        after = '-'
        if during != '-' and e['group'] != 'D' and mm['off'] is not None:
            res = mm['off'][0] - mm['M'][0]
            if res <= STOP_DB or mm['off'][1] < TONE_DB:
                after = 'stop'
            elif res >= CONT_DB:
                after = 'cont'
            else:
                after = 'partial'
        row = dict(name=e['name'], group=e['group'], during=during, after=after,
                   L=mm['L'][0] - ref_lv[0], R=mm['R'][0] - ref_lv[1], snrL=mm['L'][1], snrR=mm['R'][1],
                   res=(mm['off'][0] - mm['M'][0]) if mm['off'] is not None else None, fpk=mm['fpk'], hz=e['hz'])
        if e['group'] == 'D' and e['name'].endswith('B'):
            if during != '-':
                t = mm['on']
                env = envelope(mono, rate, e['hz'], int((t - DIP_FROM_MS - 50) * ms), int((t + DIP_TO_MS + 50) * ms),
                               DIP_SMOOTH_MS)
                at = lambda rel_ms: int((rel_ms + DIP_FROM_MS + 50) * ms)
                k = at(-DIP_FROM_MS) + int(np.argmin(env[at(-DIP_FROM_MS):at(DIP_TO_MS)]))
                pre = float(np.median(env[k - int(30 * ms):k - int(10 * ms)]))
                row['dip'] = float(env[k]) - pre
                row['dip_ms'] = k / ms - DIP_FROM_MS - 50
                row['damp'] = ('DAMP' if row['dip'] <= DAMP_DB else
                               'continuous' if row['dip'] >= CONT_DIP_DB else 'unclear')
        out.append(row)
    return out, None, w


def main():
    ap = argparse.ArgumentParser(description='OPZ のキーオンの方式・左右の出力・打ち直しの試験を、鳴らした WAV から測る')
    ap.add_argument('patch')
    ap.add_argument('wavs', nargs='+')
    ap.add_argument('--offline', action='store_true', help='オフライン描画の WAV。時刻表どおりに切る')
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    chip = next(iter(json.loads(Path(a.patch).read_text(encoding='utf-8'))['chips']))
    hyps = HYPOTHESES[chip]
    preds = {h: predict(a.patch, h) for h in hyps}
    damp_pred = {'ymfm': 'continuous', 'opm': 'continuous', 'lle': 'DAMP', 'oyk': None, 'page': None}
    takes = []
    for wav in a.wavs:
        print(f"== {wav}")
        result, why, w = judge_wav(a.patch, wav, a.offline)
        if why:
            print(f"  {why}。この録音の判定は使わない")
            continue
        takes.append({r['name']: (r.get('during'), r.get('after'), r.get('damp')) for r in result})
        if not a.offline:
            print(f"  書き込み 1 件の時間（MARK1 と MARK2 の間隔から）：{w:.3f}ms")
        head = '  '.join(f"{h:>12s}" for h in hyps)
        print(f"  {'区間':6s} {'発音':4s} {'鍵の後':7s} {'L':>6s} {'R':>6s} {'鍵の後dB':>8s} {'fpk':>7s}  {head}")
        score = {h: [0, 0] for h in hyps}
        for r in result:
            if r.get('missing'):
                print(f"  {r['name']:6s} 区間が見つからない")
                continue
            cells = []
            for h in hyps:
                pd, pa = preds[h][r['name']]
                if pd == '?':
                    cells.append(f"{'?':>12s}")
                    continue
                ok = pd == r['during'] and (r['group'] == 'D' or pa == r['after'])
                if r['group'] not in ('MARK', 'S'):
                    score[h][0 if ok else 1] += 1
                pa_s = '' if r['group'] == 'D' else f"/{pa}"
                cells.append(f"{('=' if ok else 'x') + ' ' + pd + pa_s:>12s}")
            lv = lambda v, snr: f"{v:+6.1f}" if snr >= TONE_DB else f"{'-':>6s}"
            res = f"{r['res']:+8.1f}" if r['res'] is not None and r['during'] != '-' else f"{'':8s}"
            f_warn = '' if abs(r['fpk'] / r['hz'] - 1) < 0.03 or r['during'] == '-' else ' (音程外)'
            print(f"  {r['name']:6s} {r['during']:4s} {r['after']:7s} {lv(r['L'], r['snrL'])} {lv(r['R'], r['snrR'])} "
                  f"{res} {r['fpk']:7.1f}  {'  '.join(cells)}{f_warn}")
            if 'dip' in r:
                dp = '  '.join(f"{h}: {damp_pred.get(h) or '?'}" for h in hyps)
                print(f"  {'':6s} 打ち直し：dip {r['dip']:+.1f}dB（見込みの {r['dip_ms']:+.0f}ms）→ {r['damp']}"
                      f"（見込み {dp}、tweet: DAMP）")
        print("  合った区間 / 違った区間（MARK と S を除く。? は数えない）：" +
              '、'.join(f"{h} {s[0]}/{s[1]}" for h, s in score.items()))
    if len(takes) > 1:
        print(f"== 回をまとめて（判定を使えた {len(takes)} 回）")
        diff = [n for n in takes[0] if len({t.get(n) for t in takes}) > 1]
        print(f"  区間ごとの記号（発音・鍵の後・打ち直し）が回ごとに違う区間：{len(diff)}")
        for n in diff:
            print(f"  {n:6s} " + '  '.join('/'.join(str(v) for v in t.get(n, ())) for t in takes))


if __name__ == '__main__':
    main()
