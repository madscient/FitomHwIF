"""実機の試験で鳴らすチップと、パッチ・対照のエンジン・カートリッジの対応。"""

# 試験の名前 -> (試験用パッチの名前, FMEngineTest の元のパッチ, 対照に使うエンジン)
# 試験の名前は、対照のファイル (control/<エンジン>_<試験の名前>.csv) と、compare.py などの引数に出る。
# ふつうはパッチの中のチップ名と同じ。違うものは PATCH_CHIP に書く
# 対照のエンジンは FitomEmuIF の engines[].dll に書く名前。チップに対応するものを全部並べる
TARGETS = {
    'OPLL':  ('opll',  'opll',  ['DSAemuEngine', 'YMFMEngine', 'NukedEngineApi']),
    'Y8950': ('y8950', 'y8950', ['DSAemuEngine', 'YMFMEngine']),
    'OPM':   ('opm',   'opm',   ['YMFMEngine', 'NukedEngineApi', 'FmGenEngine']),
    'OPNA':  ('opna',  'opna',  ['YMFMEngine', 'FmGenEngine']),
    'OPL4':  ('opl4',  'opl4',  ['YMFMEngine']),
    'SCC':   ('scc',   'scc',   ['DSAemuEngine']),
    'SCCP':  ('sccp',  'sccp',  ['DSAemuEngine']),
    'OPLLEX': ('opllex', 'opll', ['DSAemuEngine', 'Y8960emuEngine']),
    'OPL2EX': ('opl2ex', 'opl2', ['DSAemuEngine', 'Y8960emuEngine']),
    'SSGEX':  ('ssgex',  'ssg',  ['DSAemuEngine']),
    'SCCEX':  ('sccex',  'scc',  ['DSAemuEngine']),
    'OPM4M':  ('opm4m',  'opm',  ['YMFMEngine', 'NukedEngineApi', 'FmGenEngine']),
    'OPNB':   ('opnb',   'opnb', ['YMFMEngine', 'FmGenEngine']),
    # 元のパッチが None のものは FMEngineTest に無く、このリポジトリの道具で作る（OPL4AWM は mkawm.py）
    'OPL4AWM': ('opl4awm', None, ['YMFMEngine']),
    'Y8950ADPCM': ('y8950adpcm', None, ['DSAemuEngine', 'YMFMEngine']),  # mkadpcm.py
    # SCC の 9890h-989Fh が 9880h-988Fh のミラーかを見る（mksccmirror.py。判定は sccmirror.py）。
    # 対照の DSAemuEngine は、SCC（emu2212）がミラーを持たず、SCCEX が持つ
    'SCCMIRROR':   ('sccmirror',   None, ['DSAemuEngine']),
    'SCCEXMIRROR': ('sccexmirror', None, ['DSAemuEngine']),
    # OPL2 の 9 チャンネルの音量が揃っているかを見る（mkchvol.py。判定は chvol.py）。判定はチャンネルどうしで比べ、
    # 対照とは比べないので、対照は位置合わせ（--ref）と描画の確かめに使う 1 つだけにする
    'OPL2CHVOL':   ('opl2chvol',   None, ['DSAemuEngine']),
    'OPL2EXCHVOL': ('opl2exchvol', None, ['DSAemuEngine']),
    # OPZ のキーオンの方式・左右の出力・打ち直しのダンプを見る（mkopz.py。判定は opzkey.py）。OPMKEY は同じ書き込みを
    # 本物の YM2151 で鳴らす対照。判定は仮説ごとの模型と比べ、対照のエンジンとは比べない。YMFMEngine は OPZ の
    # ymfm の出力のうち片側（data[0]）しか出さないので、OPZKEY の対照の R は ymfm の答えではない
    'OPZKEY': ('opzkey', None, ['YMFMEngine']),
    'OPMKEY': ('opmkey', None, ['YMFMEngine']),
    # OPZ の倍率（MUL・FINE・DT2）と固定周波数（FXR・FXF・FINE）の周波数を見る（mkopz.py。判定は opzfreq.py）
    'OPZFREQ': ('opzfreq', None, ['YMFMEngine']),
    # RE:Birth のモジュール (RE1・RE4・SPFM Light)
    'OPN_8M':  ('opn_8m',  'opn',  ['YMFMEngine', 'FmGenEngine']),
    'OPN_4M':  ('opn_4m',  'opn',  ['YMFMEngine', 'FmGenEngine']),
    # FmGenEngine の OPN2 は定位を出さない (L・R の区間も中央)。対照に入れると、定位と音量の幅が 6dB 広がり、
    # 6dB 下げた区間に印が出なくなるので外す
    'OPN2_8M': ('opn2_8m', 'opn2', ['YMFMEngine', 'NukedEngineApi']),
    'OPL2':    ('opl2',    'opl2', ['DSAemuEngine', 'YMFMEngine', 'NukedEngineApi']),
    'OPL3':    ('opl3',    'opl3', ['YMFMEngine', 'NukedEngineApi']),
    'PSG':     ('psg',     'ssg',  ['EPSGemuEngine']),
}

# 試験の名前とパッチの中のチップ名が違うもの (試験の名前 -> パッチのチップ名)。
# 同じチップをクロックだけ変えて鳴らすとき、対照を分けるために試験の名前を分ける
PATCH_CHIP = {
    'OPM4M': 'OPM',  # SPFM FM の塔の OPM。SFG と Y8960 の OPM (3579545 Hz) とパッチを分ける
    'OPL4AWM': 'OPL4',  # OPL4 の AWM。FM 部の試験 (OPL4) とパッチを分ける
    'Y8950ADPCM': 'Y8950',  # Y8950 の ADPCM。FM 部の試験 (Y8950) とパッチを分ける
    'SCCMIRROR': 'SCC',      # SCC のミラーの試験。音の試験 (SCC) とパッチを分ける
    'SCCEXMIRROR': 'SCCEX',  # 同じく Y8960 の SCC
    'OPL2CHVOL': 'OPL2',       # チャンネルごとの音量の試験。音の試験 (OPL2) とパッチを分ける
    'OPL2EXCHVOL': 'OPL2EX',   # 同じく Y8960 の OPL2EX
    'OPZKEY': 'OPZ',   # OPZ の試験は今これだけだが、後から足す音の試験と名前を分けておく
    'OPMKEY': 'OPM',   # OPZKEY の対照。音の試験 (OPM) とパッチを分ける
    'OPZFREQ': 'OPZ',  # OPZ の周波数の試験
    'OPN_8M': 'OPN',    # RE1-YM2203 のオシレータ (利用者の情報)
    'OPN_4M': 'OPN',    # 同じモジュールのオシレータを 4MHz に替えたとき (替えられる、という利用者の情報)
    'OPN2_8M': 'OPN2',  # RE1-YM2612/3438 と、RE1-YMF288M+ に載せた OPN2L (利用者の情報)
}

# 装置のチップ名と、鳴らすパッチのチップ名が違うもの (装置のチップ -> パッチのチップ)。
# 対照のエンジンが装置のチップ名を持たないので、レジスタが互換のチップのパッチと対照で測る。
# FMEngineTest は、プラグインの経路では、パッチのチップ名を Open の表の鍵と表示にしか使わない
# (FMEngineTest の src/main.cpp の HWPluginTarget)
HW_PATCH_CHIP = {
    # YMF288。OPNA のうち ADPCM と分周のレジスタ (2Dh〜2Fh) が無い。opna.json が書くのは、ポート 0 の SSG (00h〜0Ah)・
    # リズム (10h・11h・18h〜1Dh)・22h・27h〜29h・2Bh と、両ポートの FM (30h〜B6h) だけで、どちらにも触れない
    'OPN3':  'OPNA',
    # 対照は YM2612 のエンジン。エンジンの名前に OPN2C を持つのは NukedEngineApi だけなので、対照を分けていない
    'OPN2C': 'OPN2',
    'OPN2L': 'OPN2',
    'SSG':   'PSG',   # RE1-89XX に載せた YMZ294。対照は AY-3-8910 のもの
    'EPSG':  'PSG',   # 同じく AY-3-8930。互換モードの音だけを鳴らす
}

# 対照を描くのに、チップのメモリの像が要るもの (試験の名前 -> PCM カタログのキー)。
# 像はリポジトリに置かず、control.py・listen.py の --pcm-catalog で渡す
MEMORY = {
    'OPL4AWM': ['OPL4AWM'],  # 内蔵の波形 ROM (YRW801)
    'Y8950ADPCM': ['ADPCM-B'],  # mkadpcm.py --image で作る
}

# 実機でも、プラグインが HWPlugin_Init でチップの RAM に像を書くもの (試験の名前 -> PCM カタログのキー)。
# mkhw.py の --pcm-catalog で渡す。内蔵の ROM (OPL4AWM) は書かないので入れない
HW_MEMORY = {
    'Y8950ADPCM': ['ADPCM-B'],
}


def patch_chip(target):
    return PATCH_CHIP.get(target, target)


def only_from_argv(argv):
    """--only の後ろに並べた試験の名前。--only が無ければ None。targets.py に無い名前があれば止める"""
    if '--only' not in argv:
        return None
    names = argv[argv.index('--only') + 1:]
    bad = [n for n in names if n not in TARGETS]
    if bad or not names:
        raise SystemExit(f'--only の名前が targets.py に無い：{" ".join(bad) or "（空）"}')
    return names


# 元のパッチのチップと違うチップで鳴らすもの (試験の名前 -> 元のパッチのチップ)。
# Y8960 の拡張部は、元のチップのレジスタに足したレジスタ (音色バンク・定位・音量) をリセットの値のまま使う。
# リセットの値は、元のチップと同じ音色・中央の定位・最大の音量
SOURCE_CHIP = {
    'OPLLEX': 'OPLL',
    'OPL2EX': 'OPL2',
    'SSGEX':  'SSG',
    'SCCEX':  'SCC',
    'PSG':    'SSG',
}

# 元のパッチからクロックを変えるもの。カートリッジのクロックに合わせる
# (FMEngineTest はクロックが HWPlugin_GetClock と違うチップを飛ばす)
CLOCK = {
    'OPNA': 8000000,  # Makoto
    'SSGEX': 1789772,  # Y8960 の SSG 部は YM2149 のクロックを受け取る。元の ssg.json は 3579545
    'OPM4M': 4000000,  # SPFM FM の塔
    'OPN_8M': 8000000,
    'OPN_4M': 4000000,
    'OPN2_8M': 8000000,
    'PSG': 1789772,      # RE1-89XX。3579545 Hz を基板で 1/2 にする
}

# クロックを変えたとき、注記の周波数をクロックの比で書き直すもの。notes.py は注記の周波数の ±6% で音を探すので、
# それを超えてずれるものを書く (OPNA の 7987200 -> 8000000 は 0.16% で、書き直さない)。
# OPN2_8M は 4.3%、OPN_4M (3993600 -> 4000000) は 0.16% で ±6% の内。OPN2_8M は探す幅の端に寄るので書き直す
RELABEL = {'OPM4M', 'OPN_8M', 'OPN2_8M'}

# OPN のパッチ (FMEngineTest の opn.json) に手を入れるもの。
#  - 初期化の頭で 2Dh を書き、分周を FM 1/6・SSG 1/4 に固定する。元のパッチは 2Dh〜2Fh を書かず、実チップの
#    リセットの後の分周に頼る
#  - SSG の区間の注記を、TP とクロックから計算した周波数 (クロック / (32 × TP)) に書き直す。元の注記は
#    その半分で、対照のエンジンの音程と合わない
OPN_FIX = {'OPN_8M', 'OPN_4M'}

# FM の音のリリースを最速 (RR = 15) にするもの。OPN 系の元のパッチは RR = 1 で、キーオフの後も音がほとんど
# 下がらず、次の区間の音に重なる。重なった音のうなりを notes.py が立ち上がりと取り違え、発音の位置が 100ms 前後
# ずれる。FM の音だけが並ぶ OPN2 では、1 区間を無音にしても印がその区間に出ない (録音機の模型)。
# OPNA・OPNB は元のままにする (実機の録音と対照がある。SSG とリズムの区間が位置の手がかりになる)
FAST_RELEASE = {'OPN_8M', 'OPN_4M', 'OPN2_8M'}

LEAD_MS = 200
RATE = 48000
