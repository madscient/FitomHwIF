/* YM2414-LLE を書き込みの時刻表で回し、SH1・SH2 の端ごとに、直前の SO のビット列を生のまま書き出す。
 *   lle_render timeline.txt out.bin total_ms
 * WAV にするのは lle_decode.py。YM2414-LLE（https://github.com/nukeykt/YM2414-LLE 、GPL-2.0）の opz_lle.c・opz_lle.h と
 * 一緒に組む。LLE のソースはこのリポジトリに入れない（このリポジトリの隣に clone する）。組み方（vcvars64 の環境で、
 * このディレクトリから）：
 *   cl /O2 /utf-8 /I ..\..\..\..\YM2414-LLE lle_render.c ..\..\..\..\YM2414-LLE\opz_lle.c
 *      /Fo<作業用のディレクトリ>\ /Fe<作業用のディレクトリ>\lle_render.exe
 * 描画は実時間の約 3 倍かかる（35 秒の音に約 100 秒）。
 * 1 件 = uint8 種類（1 = SH1、2 = SH2、+0x10 なら立ち上がり）、uint32 SY の立ち上がりで取った SO の列、
 *        uint32 SY の立ち下がりで取った SO の列（どちらも新しいビットが bit0）
 * 時刻は /IC を解いた時点を 0 とする。書き込みは 1 件ごとに GAP サイクルあける（OPZ の内部の書き込みが CH・
 * オペレータの巡回を待つため）。同じ時刻の書き込みは順に後ろへずれる。 */
#include "opz_lle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define GAP 256
#define RESET_CYCLES 4096

static ym2414_t chip;

typedef struct { double t; int reg, val; } W;

int main(int argc, char** argv)
{
    if (argc != 4) { fprintf(stderr, "usage: lle_render timeline out.bin total_ms\n"); return 1; }
    FILE* f = fopen(argv[1], "r");
    if (!f) return 2;
    W* ws = NULL; int nw = 0, cap = 0;
    double t; unsigned r, v;
    while (fscanf(f, "%lf %x %x", &t, &r, &v) == 3) {
        if (nw == cap) { cap = cap ? cap * 2 : 1024; ws = realloc(ws, cap * sizeof(W)); }
        ws[nw].t = t; ws[nw].reg = r; ws[nw].val = v; nw++;
    }
    fclose(f);
    FILE* o = fopen(argv[2], "wb");
    if (!o) return 2;
    const double fm = 3579545.0;
    const uint64_t total = (uint64_t)(atof(argv[3]) / 1000.0 * fm) + RESET_CYCLES;
    memset(&chip, 0, sizeof chip);
    chip.input.n_cs = 1; chip.input.n_wr = 1; chip.input.n_rd = 1; chip.input.n_ic = 0;
    int wi = 0, phase = 0, step = 0;
    uint64_t next_ok = 0;
    uint32_t sr = 0, sf = 0;
    int psy = 0, psh1 = 0, psh2 = 0;
    long recs = 0;
    for (uint64_t c = 0; c < total; c++) {
        if (c == RESET_CYCLES) chip.input.n_ic = 1;
        if (c > RESET_CYCLES) {
            double tms = (c - RESET_CYCLES) * 1000.0 / fm;
            if (phase == 0 && wi < nw && ws[wi].t <= tms && c >= next_ok) { phase = 1; step = 0; }
            if (phase) {
                /* アドレス：8 サイクル /WR を下げ、8 サイクル休む。データ：同じ */
                int a0 = phase == 2;
                int low = step < 8;
                chip.input.a0 = a0;
                chip.input.data = a0 ? ws[wi].val : ws[wi].reg;
                chip.input.n_cs = low ? 0 : 1;
                chip.input.n_wr = low ? 0 : 1;
                if (++step == 24) {
                    step = 0;
                    if (phase == 1) phase = 2;
                    else { phase = 0; wi++; next_ok = c + GAP; }
                }
            }
        }
        for (int h = 0; h < 2; h++) {
            OPZLLE_Clock(&chip, h);
            int sy = chip.o_sy, so = chip.o_so;
            int sh1 = chip.o_sh1, sh2 = !chip.o_sh2_pull;
            if (sy && !psy) sr = (sr << 1) | (so & 1);
            if (!sy && psy) sf = (sf << 1) | (so & 1);
            uint8_t kind = 0;
            if (sh1 != psh1) kind = 1 | (sh1 ? 0x10 : 0);
            if (kind && c > RESET_CYCLES) { fwrite(&kind, 1, 1, o); fwrite(&sr, 4, 1, o); fwrite(&sf, 4, 1, o); recs++; }
            kind = 0;
            if (sh2 != psh2) kind = 2 | (sh2 ? 0x10 : 0);
            if (kind && c > RESET_CYCLES) { fwrite(&kind, 1, 1, o); fwrite(&sr, 4, 1, o); fwrite(&sf, 4, 1, o); recs++; }
            psy = sy; psh1 = sh1; psh2 = sh2;
        }
    }
    fclose(o);
    printf("%d/%d writes, %ld records\n", wi, nw, recs);
    return 0;
}
