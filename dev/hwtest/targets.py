"""実機の試験で鳴らすチップと、パッチ・対照のエンジン・カートリッジの対応。"""

# チップ名 -> (試験用パッチの名前, FMEngineTest の元のパッチ, 対照に使うエンジン)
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
}

# 元のパッチのチップと違うチップで鳴らすもの (チップ名 -> 元のパッチのチップ)。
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
}

LEAD_MS = 200
RATE = 48000
