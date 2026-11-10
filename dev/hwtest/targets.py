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
}

# 試験の名前とパッチの中のチップ名が違うもの (試験の名前 -> パッチのチップ名)。
# 同じチップをクロックだけ変えて鳴らすとき、対照を分けるために試験の名前を分ける
PATCH_CHIP = {
    'OPM4M': 'OPM',  # SPFM FM の塔の OPM。SFG と Y8960 の OPM (3579545 Hz) とパッチを分ける
    'OPL4AWM': 'OPL4',  # OPL4 の AWM。FM 部の試験 (OPL4) とパッチを分ける
}

# 対照を描くのに、チップのメモリの像が要るもの (試験の名前 -> PCM カタログのキー)。
# 像はリポジトリに置かず、control.py・listen.py の --pcm-catalog で渡す
MEMORY = {
    'OPL4AWM': ['OPL4AWM'],  # 内蔵の波形 ROM (YRW801)
}


def patch_chip(target):
    return PATCH_CHIP.get(target, target)


# 元のパッチのチップと違うチップで鳴らすもの (試験の名前 -> 元のパッチのチップ)。
# Y8960 の拡張部は、元のチップのレジスタに足したレジスタ (音色バンク・定位・音量) をリセットの値のまま使う。
# リセットの値は、元のチップと同じ音色・中央の定位・最大の音量
SOURCE_CHIP = {
    'OPLLEX': 'OPLL',
    'OPL2EX': 'OPL2',
    'SSGEX':  'SSG',
    'SCCEX':  'SCC',
}

# 元のパッチからクロックを変えるもの。カートリッジのクロックに合わせる
# (FMEngineTest はクロックが HWPlugin_GetClock と違うチップを飛ばす)
CLOCK = {
    'OPNA': 8000000,  # Makoto
    'SSGEX': 1789772,  # Y8960 の SSG 部は YM2149 のクロックを受け取る。元の ssg.json は 3579545
    'OPM4M': 4000000,  # SPFM FM の塔
}

# クロックを変えたとき、注記の周波数をクロックの比で書き直すもの。notes.py は注記の周波数の ±6% で音を探すので、
# それを超えてずれるものだけを書く (OPNA の 7987200 -> 8000000 は 0.16% で、書き直さない)
RELABEL = {'OPM4M'}

LEAD_MS = 200
RATE = 48000
