// Stand-alone test for the separation engine (no JUCE needed).
//   g++ -O2 -std=c++17 test_separator.cpp ../Source/Separator.cpp -I../Source -o test_separator
//   ./test_separator  input.wav  output_folder
#include "Separator.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>

using namespace chop;

static bool readWav (const char* path, Audio& a, int& sr)
{
    FILE* f = fopen (path, "rb"); if (!f) return false;
    char id[4]; uint32_t sz; fread (id, 1, 4, f); fread (&sz, 4, 1, f); fread (id, 1, 4, f);
    uint16_t ch = 0, bits = 0, fmt = 0; uint32_t rate = 0;
    while (fread (id, 1, 4, f) == 4 && fread (&sz, 4, 1, f) == 1)
    {
        if (!memcmp (id, "fmt ", 4)) { fread (&fmt, 2, 1, f); fread (&ch, 2, 1, f); fread (&rate, 4, 1, f); fseek (f, 6, SEEK_CUR); fread (&bits, 2, 1, f); fseek (f, (long) sz - 16, SEEK_CUR); }
        else if (!memcmp (id, "data", 4))
        {
            if (bits != 16) { fclose (f); return false; }
            size_t n = sz / (2 * ch);
            std::vector<int16_t> raw (n * ch); fread (raw.data(), 2, raw.size(), f);
            a.assign (ch, std::vector<float> (n));
            for (size_t i = 0; i < n; ++i) for (int c = 0; c < ch; ++c) a[c][i] = raw[i * ch + c] / 32768.0f;
            sr = (int) rate; fclose (f); return true;
        }
        else fseek (f, (long) sz + (sz & 1), SEEK_CUR);
    }
    fclose (f); return false;
}

static void writeWav (const std::string& path, const Audio& a, int sr)
{
    FILE* f = fopen (path.c_str(), "wb"); if (!f) return;
    uint16_t ch = (uint16_t) a.size(), bits = 16, fmt = 1, blk = (uint16_t) (ch * 2); uint32_t n = (uint32_t) a[0].size();
    uint32_t dsz = n * blk, rsz = 36 + dsz, br = (uint32_t) sr * blk, fs = 16, rate = (uint32_t) sr;
    fwrite ("RIFF", 1, 4, f); fwrite (&rsz, 4, 1, f); fwrite ("WAVEfmt ", 1, 8, f); fwrite (&fs, 4, 1, f);
    fwrite (&fmt, 2, 1, f); fwrite (&ch, 2, 1, f); fwrite (&rate, 4, 1, f); fwrite (&br, 4, 1, f); fwrite (&blk, 2, 1, f); fwrite (&bits, 2, 1, f);
    fwrite ("data", 1, 4, f); fwrite (&dsz, 4, 1, f);
    for (uint32_t i = 0; i < n; ++i) for (int c = 0; c < ch; ++c)
    { float v = std::fmax (-1.0f, std::fmin (1.0f, a[c][i])); int16_t s = (int16_t) std::lrintf (v * 32767.0f); fwrite (&s, 2, 1, f); }
    fclose (f);
}

int main (int argc, char** argv)
{
    if (argc < 3) { printf ("usage: %s in.wav outdir\n", argv[0]); return 1; }
    Audio in; int sr = 0;
    if (!readWav (argv[1], in, sr)) { printf ("cannot read wav\n"); return 1; }
    std::string out = argv[2]; mkdir (out.c_str(), 0755);

    std::array<Audio, kNumStems> stems;
    auto t0 = std::chrono::steady_clock::now();
    bool ok = separate (in, sr, stems, nullptr, nullptr);
    double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();

    const char* names[] = { "kick", "snare", "hats", "melody" };
    double tot = 0, en[4] = {};
    for (int g = 0; g < 4; ++g) { for (auto& c : stems[g]) for (float v : c) en[g] += (double) v * v; tot += en[g]; }

    float maxErr = 0;
    for (size_t c = 0; c < in.size(); ++c) for (size_t i = 0; i < in[c].size(); ++i)
    { float s = 0; for (int g = 0; g < 4; ++g) s += stems[g][c][i]; maxErr = std::fmax (maxErr, std::fabs (s - in[c][i])); }

    printf ("%s: %.1fs audio, separated in %.1fs (ok=%d), sum-back error %.5f\n", argv[1], (double) in[0].size() / sr, secs, ok, maxErr);
    for (int g = 0; g < 4; ++g)
    {
        auto hits = extractOneShots (stems[g], sr, 4);
        printf ("  %-7s energy %3.0f%%  one-shots %zu\n", names[g], 100.0 * en[g] / (tot + 1e-12), hits.size());
        writeWav (out + "/" + names[g] + "_stem.wav", stems[g], sr);
        for (size_t h = 0; h < hits.size(); ++h) writeWav (out + "/" + names[g] + "_" + std::to_string (h + 1) + ".wav", hits[h], sr);
    }
    return ok ? 0 : 2;
}
