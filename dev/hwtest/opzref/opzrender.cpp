// ymfm の ym2414 / ym2151 を、書き込みの時刻表から直接回してステレオの WAV を書く（YMEngine を通さない）。
//   opzrender <OPZ|OPM> <timeline.txt> <out.wav> <total_ms>
// timeline.txt は timeline.py が作る。1 行に「時刻(ms) レジスタ(16進) 値(16進)」で、時刻の順に並ぶ。
// YMEngine を通さないのは、YMEngine が ymfm の OPZ の出力の片側しか出さない版があるため。
// 組み方（vcvars64 の環境で、このディレクトリから。YMEngine をこのリポジトリの隣に置く）：
//   cl /std:c++20 /EHsc /O2 /utf-8 /I ..\..\..\..\YMEngine\extern\ymfm\src opzrender.cpp
//      ..\..\..\..\YMEngine\extern\ymfm\src\ymfm_opz.cpp ..\..\..\..\YMEngine\extern\ymfm\src\ymfm_opm.cpp
//      /Fo<作業用のディレクトリ>\ /Fe<作業用のディレクトリ>\opzrender.exe
#include "ymfm_opz.h"
#include "ymfm_opm.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <string>

struct Intf : ymfm::ymfm_interface {};

struct Write { double t; uint8_t reg, val; };

static void put32(FILE* f, uint32_t v) { fwrite(&v, 4, 1, f); }
static void put16(FILE* f, uint16_t v) { fwrite(&v, 2, 1, f); }

template <typename Chip>
static int run(const std::vector<Write>& ws, const char* out, double total_ms)
{
    Intf intf;
    Chip chip(intf);
    chip.reset();
    const uint32_t clock = 3579545;
    const uint32_t rate = chip.sample_rate(clock);
    const uint64_t n = uint64_t(total_ms * rate / 1000.0);
    std::vector<int16_t> pcm;
    pcm.reserve(n * 2);
    size_t wi = 0;
    typename Chip::output_data o;
    for (uint64_t i = 0; i < n; ++i) {
        const double t = i * 1000.0 / rate;
        while (wi < ws.size() && ws[wi].t <= t) {
            chip.write_address(ws[wi].reg);
            chip.write_data(ws[wi].val);
            ++wi;
        }
        chip.generate(&o, 1);
        for (int c = 0; c < 2; ++c) {
            int32_t v = o.data[c];
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            pcm.push_back(int16_t(v));
        }
    }
    FILE* f = fopen(out, "wb");
    if (!f) return 2;
    const uint32_t bytes = uint32_t(pcm.size() * 2);
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate); put32(f, rate * 4);
    put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, bytes);
    fwrite(pcm.data(), 2, pcm.size(), f);
    fclose(f);
    printf("rate %u, %llu frames, %zu writes\n", rate, (unsigned long long)n, wi);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc != 5) { fprintf(stderr, "usage: opzrender <OPZ|OPM> timeline out.wav total_ms\n"); return 1; }
    FILE* f = fopen(argv[2], "r");
    if (!f) return 2;
    std::vector<Write> ws;
    double t; unsigned r, v;
    while (fscanf(f, "%lf %x %x", &t, &r, &v) == 3) ws.push_back({t, uint8_t(r), uint8_t(v)});
    fclose(f);
    const double total = atof(argv[4]);
    if (!strcmp(argv[1], "OPZ")) return run<ymfm::ym2414>(ws, argv[3], total);
    if (!strcmp(argv[1], "OPM")) return run<ymfm::ym2151>(ws, argv[3], total);
    return 1;
}
