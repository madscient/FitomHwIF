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
}

# 元のパッチからクロックを変えるもの。カートリッジのクロックに合わせる
# (FMEngineTest はクロックが HWPlugin_GetClock と違うチップを飛ばす)
CLOCK = {
    'OPNA': 8000000,  # Makoto
}

LEAD_MS = 200
RATE = 48000
