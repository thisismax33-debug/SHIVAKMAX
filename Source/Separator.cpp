#include "Separator.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <random>

namespace chop
{
namespace
{
    constexpr int   kN    = 2048;           // FFT size
    constexpr int   kHop  = 512;            // hop size (N / 4)
    constexpr int   kF    = kN / 2 + 1;     // number of frequency bins
    constexpr int   kK    = 9;              // number of NMF components
    constexpr float kEps  = 1.0e-10f;
    constexpr double kPi  = 3.14159265358979323846;
    constexpr float kHannSquareSum = 1.5f;  // sum of hann^2 at hop N/4

    using Cx = std::complex<float>;

    // ------------------------------------------------------------------ FFT
    struct Fft
    {
        Fft()
        {
            int bits = 0;
            while ((1 << bits) < kN) ++bits;

            rev.resize (kN);
            for (int i = 0; i < kN; ++i)
            {
                int r = 0;
                for (int b = 0; b < bits; ++b)
                    if (i & (1 << b)) r |= 1 << (bits - 1 - b);
                rev[(size_t) i] = r;
            }

            twRe.resize (kN / 2);
            twIm.resize (kN / 2);
            for (int i = 0; i < kN / 2; ++i)
            {
                twRe[(size_t) i] = (float)  std::cos (2.0 * kPi * i / kN);
                twIm[(size_t) i] = (float) -std::sin (2.0 * kPi * i / kN);
            }
        }

        void run (Cx* a, bool inverse) const
        {
            for (int i = 0; i < kN; ++i)
                if (i < rev[(size_t) i]) std::swap (a[i], a[rev[(size_t) i]]);

            for (int len = 2; len <= kN; len <<= 1)
            {
                const int half = len >> 1, step = kN / len;
                for (int i = 0; i < kN; i += len)
                    for (int j = 0; j < half; ++j)
                    {
                        const float wr = twRe[(size_t) (j * step)];
                        const float wi = inverse ? -twIm[(size_t) (j * step)] : twIm[(size_t) (j * step)];
                        const Cx u = a[i + j];
                        const Cx x = a[i + j + half];
                        const float vr = x.real() * wr - x.imag() * wi;
                        const float vi = x.real() * wi + x.imag() * wr;
                        a[i + j]        = Cx (u.real() + vr, u.imag() + vi);
                        a[i + j + half] = Cx (u.real() - vr, u.imag() - vi);
                    }
            }

            if (inverse)
            {
                const float s = 1.0f / (float) kN;
                for (int i = 0; i < kN; ++i) a[i] *= s;
            }
        }

        std::vector<int>   rev;
        std::vector<float> twRe, twIm;
    };

    std::vector<float> makeHann()
    {
        std::vector<float> w ((size_t) kN);
        for (int i = 0; i < kN; ++i)
            w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / kN));
        return w;
    }

    inline bool cancelled (const std::atomic<bool>* c) { return c != nullptr && c->load(); }
    inline void report (const ProgressFn& p, float f, const char* t) { if (p) p (f, t); }

    float medianOf (float* tmp, int n)
    {
        std::nth_element (tmp, tmp + n / 2, tmp + n);
        return tmp[n / 2];
    }

    // Starting templates for the NMF so the components land on kick / snare / hat shapes.
    std::vector<float> makeTemplates (double sr)
    {
        std::vector<float> freq ((size_t) kF);
        for (int f = 0; f < kF; ++f) freq[(size_t) f] = (float) (f * sr / kN);

        auto bump = [&] (float c, float w, int f)
        {
            const float lf = std::log2 (std::max (freq[(size_t) f], 20.0f));
            const float d  = (lf - std::log2 (c)) / w;
            return std::exp (-0.5f * d * d);
        };
        auto shelf = [&] (float lo, float hi, int f)
        {
            return (freq[(size_t) f] >= lo && freq[(size_t) f] <= hi ? 1.0f : 0.0f) + 0.02f;
        };

        std::mt19937 rng (0);
        std::uniform_real_distribution<float> uni (0.0f, 1.0f);

        std::vector<float> W ((size_t) kF * kK);
        for (int f = 0; f < kF; ++f)
        {
            float* row = &W[(size_t) f * kK];
            row[0] = bump (50.0f, 0.25f, f);                                   // kick low
            row[1] = bump (80.0f, 0.30f, f);                                   // kick high
            row[2] = bump (200.0f, 0.4f, f) + 0.5f * shelf (2000, 6000, f);    // snare
            row[3] = bump (300.0f, 0.5f, f) + 0.8f * shelf (1500, 5000, f);    // snare 2
            row[4] = shelf (6000, 12000, f);                                   // hat closed
            row[5] = shelf (9000, 16000, f);                                   // hat open
            row[6] = bump (900.0f, 0.5f, f);                                   // mid perc
            row[7] = shelf (3000, 7000, f);                                    // click / perc
            row[8] = uni (rng) + 0.05f;                                        // free component
        }

        for (int k = 0; k < kK; ++k)
        {
            float s = 0;
            for (int f = 0; f < kF; ++f) s += W[(size_t) f * kK + (size_t) k];
            for (int f = 0; f < kF; ++f) W[(size_t) f * kK + (size_t) k] /= (s + kEps);
        }
        return W;
    }
}   // namespace

//==============================================================================
bool separate (const Audio& input, double sr,
               std::array<Audio, kNumStems>& stems,
               const ProgressFn& progress,
               const std::atomic<bool>* cancel)
{
    const int numCh = (int) input.size();
    if (numCh == 0 || input[0].empty()) return false;
    const int len = (int) input[0].size();

    const Fft fft;
    const std::vector<float> win = makeHann();

    const int T = (len - 1 + kN - kHop) / kHop + 1;   // number of frames
    auto frameStart = [] (int t) { return t * kHop - (kN - kHop); };

    // ---------------------------------------------------------- 1. STFT
    report (progress, 0.05f, "Analysing sound...");
    std::vector<std::vector<Cx>> spec ((size_t) numCh, std::vector<Cx> ((size_t) T * kF));
    {
        std::vector<Cx> buf ((size_t) kN);
        for (int ch = 0; ch < numCh; ++ch)
            for (int t = 0; t < T; ++t)
            {
                const int s0 = frameStart (t);
                for (int i = 0; i < kN; ++i)
                {
                    const int idx = s0 + i;
                    const float v = (idx >= 0 && idx < len) ? input[(size_t) ch][(size_t) idx] : 0.0f;
                    buf[(size_t) i] = Cx (v * win[(size_t) i], 0.0f);
                }
                fft.run (buf.data(), false);
                std::copy (buf.begin(), buf.begin() + kF, spec[(size_t) ch].begin() + (size_t) t * kF);
            }
    }
    if (cancelled (cancel)) return false;

    // magnitude, laid out [f * T + t]
    std::vector<float> mag ((size_t) kF * T, 0.0f);
    for (int ch = 0; ch < numCh; ++ch)
        for (int t = 0; t < T; ++t)
            for (int f = 0; f < kF; ++f)
                mag[(size_t) f * T + t] += std::abs (spec[(size_t) ch][(size_t) t * kF + f]) / (float) numCh;

    // ---------------------------------------------------------- 2. pitched vs drums
    report (progress, 0.15f, "Splitting melody from drums...");
    std::vector<float> Mh ((size_t) kF * T);   // "melody" mask
    {
        std::vector<float> Hm ((size_t) kF * T), Pm ((size_t) kF * T);
        float tmp[64];

        for (int f = 0; f < kF; ++f)
        {
            const float* row = &mag[(size_t) f * T];
            for (int t = 0; t < T; ++t)
            {
                for (int j = 0; j < 31; ++j)
                    tmp[j] = row[std::min (T - 1, std::max (0, t + j - 15))];
                Hm[(size_t) f * T + t] = medianOf (tmp, 31);
            }
        }
        if (cancelled (cancel)) return false;

        for (int t = 0; t < T; ++t)
            for (int f = 0; f < kF; ++f)
            {
                for (int j = 0; j < 17; ++j)
                    tmp[j] = mag[(size_t) std::min (kF - 1, std::max (0, f + j - 8)) * T + t];
                Pm[(size_t) f * T + t] = medianOf (tmp, 17);
            }

        for (size_t i = 0; i < Mh.size(); ++i)
        {
            const float h2 = Hm[i] * Hm[i], p2 = Pm[i] * Pm[i];
            Mh[i] = h2 / (h2 + p2 + kEps);
        }
    }
    if (cancelled (cancel)) return false;

    // ---------------------------------------------------------- 3. NMF on the drum part
    std::vector<float> V ((size_t) kF * T);
    for (size_t i = 0; i < V.size(); ++i) V[i] = mag[i] * (1.0f - Mh[i]) + kEps;
    mag.clear(); mag.shrink_to_fit();

    std::vector<float> W = makeTemplates (sr);
    std::vector<float> H ((size_t) kK * T);
    {
        std::mt19937 rng (1);
        std::uniform_real_distribution<float> uni (0.0f, 1.0f);
        for (auto& h : H) h = uni (rng) + 0.1f;
    }

    std::vector<float> R ((size_t) kF * T), num ((size_t) kK * T), wh ((size_t) T);

    auto computeRatio = [&]
    {
        for (int f = 0; f < kF; ++f)
        {
            std::fill (wh.begin(), wh.end(), 0.0f);
            for (int k = 0; k < kK; ++k)
            {
                const float w = W[(size_t) f * kK + (size_t) k];
                const float* hk = &H[(size_t) k * T];
                for (int t = 0; t < T; ++t) wh[(size_t) t] += w * hk[t];
            }
            for (int t = 0; t < T; ++t)
                R[(size_t) f * T + t] = V[(size_t) f * T + t] / (wh[(size_t) t] + kEps);
        }
    };

    const int iterations = 100;
    for (int it = 0; it < iterations; ++it)
    {
        if (cancelled (cancel)) return false;
        report (progress, 0.20f + 0.60f * (float) it / (float) iterations, "Finding kick, snare and hats...");

        computeRatio();

        std::fill (num.begin(), num.end(), 0.0f);
        for (int f = 0; f < kF; ++f)
            for (int k = 0; k < kK; ++k)
            {
                const float w = W[(size_t) f * kK + (size_t) k];
                const float* r = &R[(size_t) f * T];
                float* nk = &num[(size_t) k * T];
                for (int t = 0; t < T; ++t) nk[t] += w * r[t];
            }
        for (int k = 0; k < kK; ++k)
        {
            float cs = 0;
            for (int f = 0; f < kF; ++f) cs += W[(size_t) f * kK + (size_t) k];
            for (int t = 0; t < T; ++t)
                H[(size_t) k * T + t] *= num[(size_t) k * T + t] / (cs + kEps);
        }

        computeRatio();

        std::array<float, kK> hsum {};
        for (int k = 0; k < kK; ++k)
            for (int t = 0; t < T; ++t) hsum[(size_t) k] += H[(size_t) k * T + t];

        for (int f = 0; f < kF; ++f)
            for (int k = 0; k < kK; ++k)
            {
                const float* r = &R[(size_t) f * T];
                const float* hk = &H[(size_t) k * T];
                float s = 0;
                for (int t = 0; t < T; ++t) s += r[t] * hk[t];
                W[(size_t) f * kK + (size_t) k] *= s / (hsum[(size_t) k] + kEps);
            }
        for (int k = 0; k < kK; ++k)
        {
            float cs = 0;
            for (int f = 0; f < kF; ++f) cs += W[(size_t) f * kK + (size_t) k];
            for (int f = 0; f < kF; ++f) W[(size_t) f * kK + (size_t) k] /= (cs + kEps);
        }
    }
    V.clear(); V.shrink_to_fit(); R.clear(); R.shrink_to_fit(); num.clear(); num.shrink_to_fit();

    // ---------------------------------------------------------- 4. name the components
    report (progress, 0.82f, "Naming the sounds...");
    std::array<int, kK> group {};
    for (int k = 0; k < kK; ++k)
    {
        float total = 0, low = 0, high = 0;
        for (int f = 0; f < kF; ++f)
        {
            const float w = W[(size_t) f * kK + (size_t) k];
            const float fr = (float) (f * sr / kN);
            total += w;
            if (fr < 200.0f)   low  += w;
            if (fr >= 4500.0f) high += w;
        }
        low /= (total + kEps);
        high /= (total + kEps);
        group[(size_t) k] = low > 0.5f ? kKick : (high > 0.55f ? kHats : kSnare);
    }

    // H transposed for fast per-frame access
    std::vector<float> Ht ((size_t) T * kK);
    for (int k = 0; k < kK; ++k)
        for (int t = 0; t < T; ++t) Ht[(size_t) t * kK + (size_t) k] = H[(size_t) k * T + t];
    H.clear(); H.shrink_to_fit();

    // ---------------------------------------------------------- 5. build the stems
    for (auto& s : stems)
    {
        s.assign ((size_t) numCh, std::vector<float> ((size_t) len, 0.0f));
    }

    std::vector<Cx> buf ((size_t) kN);
    std::array<std::vector<float>, kNumStems> mask;
    for (auto& m : mask) m.resize ((size_t) kF);

    for (int t = 0; t < T; ++t)
    {
        if ((t & 63) == 0)
        {
            if (cancelled (cancel)) return false;
            report (progress, 0.85f + 0.12f * (float) t / (float) T, "Building the separate sounds...");
        }

        for (int f = 0; f < kF; ++f)
        {
            float tot = kEps;
            std::array<float, kNumStems> part { 0, 0, 0, 0 };
            for (int k = 0; k < kK; ++k)
            {
                const float c = W[(size_t) f * kK + (size_t) k] * Ht[(size_t) t * kK + (size_t) k];
                tot += c;
                part[(size_t) group[(size_t) k]] += c;
            }
            const float mh = Mh[(size_t) f * T + t];
            const float mp = 1.0f - mh;
            mask[kKick][(size_t) f]   = part[kKick]  / tot * mp;
            mask[kSnare][(size_t) f]  = part[kSnare] / tot * mp;
            mask[kHats][(size_t) f]   = part[kHats]  / tot * mp;
            mask[kMelody][(size_t) f] = mh;
        }

        const int s0 = frameStart (t);
        for (int ch = 0; ch < numCh; ++ch)
        {
            const Cx* X = &spec[(size_t) ch][(size_t) t * kF];
            for (int g = 0; g < kNumStems; ++g)
            {
                for (int f = 0; f < kF; ++f) buf[(size_t) f] = X[f] * mask[(size_t) g][(size_t) f];
                buf[0] = Cx (buf[0].real(), 0.0f);
                buf[(size_t) kN / 2] = Cx (buf[(size_t) kN / 2].real(), 0.0f);
                for (int f = 1; f < kN / 2; ++f) buf[(size_t) (kN - f)] = std::conj (buf[(size_t) f]);

                fft.run (buf.data(), true);

                auto& out = stems[(size_t) g][(size_t) ch];
                for (int i = 0; i < kN; ++i)
                {
                    const int idx = s0 + i;
                    if (idx >= 0 && idx < len)
                        out[(size_t) idx] += buf[(size_t) i].real() * win[(size_t) i] / kHannSquareSum;
                }
            }
        }
    }

    report (progress, 0.97f, "Cutting samples...");
    return true;
}

//==============================================================================
std::vector<Audio> extractOneShots (const Audio& stem, double sr, int maxHits)
{
    std::vector<Audio> result;
    if (stem.empty() || stem[0].empty() || maxHits <= 0) return result;

    const int numCh = (int) stem.size();
    const int len   = (int) stem[0].size();

    std::vector<float> mono ((size_t) len, 0.0f);
    for (int ch = 0; ch < numCh; ++ch)
        for (int i = 0; i < len; ++i) mono[(size_t) i] += stem[(size_t) ch][(size_t) i] / (float) numCh;

    // loudness in short frames
    const int hop = 128, win = 256;
    const int nFrames = std::max (0, (len - win) / hop + 1);
    if (nFrames < 4) return result;

    std::vector<float> db ((size_t) nFrames);
    float maxDb = -200.0f;
    for (int i = 0; i < nFrames; ++i)
    {
        double e = 0;
        for (int j = 0; j < win; ++j) { const float v = mono[(size_t) (i * hop + j)]; e += (double) v * v; }
        db[(size_t) i] = 20.0f * std::log10 ((float) std::sqrt (e / win) + 1.0e-5f);
        maxDb = std::max (maxDb, db[(size_t) i]);
    }
    if (maxDb < -70.0f) return result;     // stem is basically silent

    // find the start of each hit
    std::vector<int> onsets;
    const int minGap = (int) (0.08 * sr);
    int last = -minGap * 2;
    if (db[0] > maxDb - 20.0f) { onsets.push_back (0); last = 0; }
    for (int i = 3; i < nFrames; ++i)
    {
        const float d = db[(size_t) i] - db[(size_t) (i - 3)];
        if (d > 9.0f && db[(size_t) i] > maxDb - 35.0f)
        {
            const int s = (i - 3) * hop;
            if (s - last >= minGap) { onsets.push_back (s); last = s; }
        }
    }

    struct Hit { float peak; Audio audio; };
    std::vector<Hit> hits;
    for (size_t j = 0; j < onsets.size(); ++j)
    {
        const int s = onsets[j];
        int e = (j + 1 < onsets.size()) ? onsets[j + 1] : len;
        e = std::min (e, s + (int) (0.45 * sr));
        const int n = e - s;
        if (n < (int) (0.03 * sr)) continue;

        Hit h;
        h.audio.assign ((size_t) numCh, std::vector<float> ((size_t) n));
        h.peak = 0;
        const int fi = std::max (1, (int) (0.0015 * sr));
        const int fo = std::min (n / 4, std::max (1, (int) (0.010 * sr)));
        for (int ch = 0; ch < numCh; ++ch)
            for (int i = 0; i < n; ++i)
            {
                float v = stem[(size_t) ch][(size_t) (s + i)];
                if (i < fi)      v *= (float) i / (float) fi;
                if (i >= n - fo) v *= (float) (n - 1 - i) / (float) fo;
                h.audio[(size_t) ch][(size_t) i] = v;
                h.peak = std::max (h.peak, std::abs (v));
            }
        hits.push_back (std::move (h));
    }
    if (hits.empty()) return result;

    // keep the strong ones, spread across the loop for variety
    float maxPeak = 0;
    for (auto& h : hits) maxPeak = std::max (maxPeak, h.peak);
    std::vector<size_t> cand;
    for (size_t i = 0; i < hits.size(); ++i)
        if (hits[i].peak >= 0.4f * maxPeak) cand.push_back (i);

    std::vector<size_t> chosen;
    const size_t take = std::min ((size_t) maxHits, cand.size());
    for (size_t i = 0; i < take; ++i) chosen.push_back (cand[i * cand.size() / take]);

    const float target = std::pow (10.0f, -1.0f / 20.0f);   // -1 dB
    for (size_t idx : chosen)
    {
        Audio a = std::move (hits[idx].audio);
        const float g = hits[idx].peak > 1.0e-6f ? target / hits[idx].peak : 1.0f;
        for (auto& c : a) for (auto& v : c) v *= g;
        result.push_back (std::move (a));
    }
    return result;
}

} // namespace chop
