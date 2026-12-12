// =============================================================================
//  Style Character - the colour of a mastering style, before the master
//  (single header, C++17, no dependencies; written for MnauCut, made to be
//  taken over into Korgus Sequencer as it is)
//
//  What the styles of Korgus Master only hint at (their tables differ by about
//  a dB), this makes heard as character - not loudness: the master after it
//  brings every style to the same target loudness.
//
//  Signal flow (stereo, in place):
//    in -> tone EQ: high-pass, low shelf, two bells, high shelf (per style)
//       -> de-esser (Gentle / Vocal): a 7 kHz bell turned down only while the
//          5-10 kHz band stands out over the voice's body, 1-4 kHz (sibilants),
//          linked L/R
//       -> bass harmonics (Hip-hop / EDM): the bass below 100 Hz saturated,
//          only its harmonics (above 150 Hz) added - heard on small speakers,
//          no more sub for the limiter to pump on
//       -> saturation, 4x oversampled (linear-phase FIR polyphase, Kaiser
//          beta 8, 121 taps): tanh with a bias (even harmonics), on the sound
//          brought to a steady level first (-18 dBFS RMS of the mid, 0.4 s) so
//          the character does not depend on how loud the song was recorded
//       -> width: M/S, the side above 160 Hz (Linkwitz-Riley 4th order)
//          widened (or narrowed), the side below it removed (the bass always
//          mono); the mid untouched, so the mono sum is exactly what came in
//          and no beat moves; the widening backs off before the side outweighs
//          the mid (the correlation does not go below zero because of it)
//
//  Latency: 30 samples at any sample rate (the oversampling filters), also
//  when bypassed (a delay line) and for the hidden flat style.
//
//  Strength 0..1 scales every part of a style (0 = Balanced: no colour, the
//  bass mono only).
//
//  Typical use:
//    korgus::StyleCharacter c;
//    c.prepare (sampleRate);
//    c.setStyle (style, strength);     // any thread, any time
//    c.process (L, R, n);              // audio thread, in place
// =============================================================================
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <initializer_list>

namespace korgus
{

class StyleCharacter
{
public:
    // Balanced, Pop, Rock, Hip-hop / EDM, Acoustic, Gentle / Vocal (as Korgus
    // Master), and the hidden flat one (only the delay: for tests).
    static constexpr int kNumStyles = 6;
    static constexpr int kStyleFlat = 6;
    static constexpr int kOver = 4;
    static constexpr int kTaps = 121;
    static constexpr int kLatency = (kTaps - 1) / kOver;   // up 15 + down 15
    static constexpr double kPi = 3.14159265358979323846;

    struct Def
    {
        float hpHz;                    // high-pass (0 = none)
        float lsHz, lsDb;              // low shelf
        float b1Hz, b1Db, b1Q;         // bell 1
        float b2Hz, b2Db, b2Q;         // bell 2
        float hsHz, hsDb;              // high shelf
        float drive, bias;             // saturation (0 = none), its asymmetry
        float bassHarm;                // bass harmonics added (0 = none)
        float deEssDb;                 // de-esser's most (0 = none)
        float width;                   // side above 160 Hz (1 = as it is)
    };

    static const Def& styleDef (int i) noexcept
    {
        static const Def s[kNumStyles + 1] = {
            // Balanced: no colour
            { 0, 100, 0, 300, 0, 1, 3000, 0, 1, 10000, 0, 0, 0, 0, 0, 1.0f },
            // Pop: clear and close - less mud, presence and air, a touch of warmth, wider
            { 0, 100, 0, 300, -2.0f, 1.0f, 3000, 1.75f, 0.9f, 10000, 2.0f, 0.6f, 0.15f, 0, 0, 1.15f },
            // Rock: the middle forward, tape-like grit, highs rounded
            { 0, 100, 0, 1500, 2.0f, 0.8f, 3000, 0, 1, 10000, -1.0f, 1.4f, 0.05f, 0, 0, 1.05f },
            // Hip-hop / EDM: big bass heard on a phone too - more sub, its harmonics, the middle cleared, wide highs
            { 0, 70, 2.5f, 300, -2.5f, 1.0f, 3000, 0, 1, 10000, 0, 0.5f, 0.1f, 0.5f, 0, 1.25f },
            // Acoustic: natural and open - no saturation, rumble cut, a little more air
            { 50, 100, 0, 300, 0, 1, 3000, 0, 1, 10000, 1.0f, 0, 0, 0, 0, 1.0f },
            // Gentle / Vocal: warm and soft - warmth at 200 Hz, sibilants tamed, the voice in the middle
            { 0, 100, 0, 200, 1.5f, 0.9f, 3000, 0, 1, 10000, 0, 0.5f, 0.2f, 0, 8.0f, 0.9f },
            // Flat (hidden): nothing
            { 0, 100, 0, 300, 0, 1, 3000, 0, 1, 10000, 0, 0, 0, 0, 0, 1.0f },
        };
        return s[std::min (std::max (i, 0), kNumStyles)];
    }

    /// Style `i` at `strength` 0..1 (0 = Balanced).
    static Def scaled (int i, float strength) noexcept
    {
        const float k = clamp01 (strength);
        Def d = styleDef (i);
        d.hpHz = d.hpHz > 0 ? 20.0f + (d.hpHz - 20.0f) * k : 0.0f;
        d.lsDb *= k; d.b1Db *= k; d.b2Db *= k; d.hsDb *= k;
        d.drive *= k; d.bassHarm *= k; d.deEssDb *= k;
        d.width = 1.0f + (d.width - 1.0f) * k;
        return d;
    }

    /// The tone EQ of style `i` at `strength`: its gain at `hz` (dB) - for a
    /// window drawing the curve.
    static double responseDb (int i, float strength, double hz, double sampleRate = 48000.0) noexcept
    {
        Coef c[5]; design (scaled (i, strength), sampleRate, c);
        double g = 0.0;
        const int n = scaled (i, strength).hpHz > 0 ? 5 : 4;
        for (int k = 0; k < n; ++k) g += c[k].magDb (hz, sampleRate);
        return g;
    }

    /// The width of style `i` at `strength` (1 = as it is).
    static float widthOf (int i, float strength) noexcept { return scaled (i, strength).width; }

    struct Meters
    {
        float deEssDb = 0.0f;          // de-esser now (dB taken off at 7 kHz, >= 0)
        float correlationMin = 1.0f;   // lowest L/R correlation of 100 ms pieces since resetMeters()
        float width = 1.0f;            // the width now (after backing off)
    };

    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
        designProto();
        const double t = 1.0 / sr;
        envK = 1.0 - std::exp (-t / 0.4);
        atkK = 1.0 - std::exp (-t / 0.001);
        relK = 1.0 - std::exp (-t / 0.060);
        dcK = 1.0 - std::exp (-2.0 * kPi * 10.0 / sr);
        parK = 1.0 - std::exp (-(double) kTick / (sr * 0.03));
        piece = std::max (1, (int) (sr * 0.1));
        const Coef hp = Coef::highpass (160.0, 0.70710678, sr);
        for (int k = 0; k < 2; ++k) sHi[k].c = hp;
        Coef bl = Coef::lowpass (100.0, 0.70710678, sr), bh = Coef::highpass (150.0, 0.70710678, sr);
        for (int k = 0; k < 2; ++k) { bLo[k].c = bl; bHi[k].c = bh; }
        sib[0].c = Coef::highpass (5000.0, 0.70710678, sr);
        sib[1].c = Coef::lowpass (std::min (10000.0, sr * 0.45), 0.70710678, sr);
        voc[0].c = Coef::highpass (1000.0, 0.70710678, sr);
        voc[1].c = Coef::lowpass (4000.0, 0.70710678, sr);
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : ch) c.clear();
        for (auto* f : { &sHi[0], &sHi[1], &bLo[0], &bLo[1], &bHi[0], &bHi[1], &sib[0], &sib[1], &voc[0], &voc[1] }) f->clear();
        env = 1.0e-4; eBand = eFull = 1.0e-9; em = es = 1.0e-9;
        tick = 0; snap = true; deEss = 0.0; wNow = 1.0;
        std::memset (delay, 0, sizeof (delay)); dw = 0;
        resetMeters();
    }

    void setStyle (int style, float strength) noexcept
    {
        uStyle.store (std::min (std::max (style, 0), kNumStyles));
        uStrength.store (std::isfinite (strength) ? clamp01 (strength) : 1.0f);
    }

    /// Only the delay (A/B): what came in, as late as the character makes it.
    void setBypass (bool on) noexcept { uBypass.store (on); }

    int getLatencySamples() const noexcept { return kLatency; }

    Meters getMeters() const noexcept
    {
        Meters m; m.deEssDb = mDeEss.load(); m.correlationMin = mCorr.load(); m.width = mWidth.load(); return m;
    }
    void resetMeters() noexcept { corrLow = 1.0; mCorr.store (1.0f); pl = pr = plr = 0.0; pn = 0; }

    void process (float* L, float* R, int n) noexcept
    {
        const int st = uStyle.load();
        const bool flat = st == kStyleFlat || uBypass.load();
        for (int i = 0; i < n; ++i)
        {
            const float l = clean (L[i]), r = R ? clean (R[i]) : l;
            if (flat)
            {
                // only the delay
                const float ol = delay[dw][0], orr = delay[dw][1];
                delay[dw][0] = l; delay[dw][1] = r; dw = (dw + 1) % kLatency;
                L[i] = ol; if (R) R[i] = orr;
                snap = true;
                continue;
            }
            if (tick == 0) controlTick();
            tick = (tick + 1) % kTick;
            double x[2] = { l, r };
            // ---- tone EQ ---------------------------------------------------------
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < 5; ++k)
                    if (k < 4 || hpOn) x[c] = ch[c].eq[k].run (x[c]);
            // ---- de-esser --------------------------------------------------------
            if (cur.deEssDb > 0.01)
            {
                const double m = 0.5 * (x[0] + x[1]);
                const double b = sib[1].run (sib[0].run (m)), v = voc[1].run (voc[0].run (m));
                const double b2 = b * b, m2 = v * v;
                eBand += (b2 > eBand ? atkK : relK) * (b2 - eBand);
                eFull += (m2 > eFull ? atkK : relK) * (m2 - eFull);
                for (int c = 0; c < 2; ++c) x[c] = ch[c].ess.run (x[c]);
            }
            // ---- bass harmonics --------------------------------------------------
            const double m = 0.5 * (x[0] + x[1]);
            env += envK * (m * m - env);
            const double g = std::min (16.0, std::max (0.25, 0.12589254 / std::sqrt (env + 1.0e-12)));
            if (cur.bassHarm > 1.0e-4)
            {
                const double lo = bLo[1].run (bLo[0].run (m)) * g;
                const double h = (std::tanh (2.5 * (lo + 0.3)) - std::tanh (0.75)) / (2.5 * g);
                const double add = cur.bassHarm * bHi[1].run (bHi[0].run (h));
                x[0] += add; x[1] += add;
            }
            // ---- saturation, 4x oversampled --------------------------------------
            for (int c = 0; c < 2; ++c) x[c] = ch[c].saturate (*this, x[c], g);
            // ---- width: side above 160 Hz, the bass mono ------------------------
            const double mm = 0.5 * (x[0] + x[1]), ss = 0.5 * (x[0] - x[1]);
            // (the mid untouched: the mono sum and every beat's place exactly as they were)
            const double mOut = mm;
            const double sOut = sHi[1].run (sHi[0].run (ss));
            em += envK * (mOut * mOut - em); es += envK * (sOut * sOut - es);
            const double so = sOut * wNow;
            const float ol = (float) (mOut + so), orr = (float) (mOut - so);
            meter (ol, orr);
            L[i] = ol; if (R) R[i] = orr;
        }
    }

private:
    static constexpr int kTick = 32;
    static constexpr int kPhase = (kTaps + kOver - 1) / kOver;   // 31 taps a phase

    struct Coef
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        static Coef make (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
        { Coef c; c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0; c.a1 = a1 / a0; c.a2 = a2 / a0; return c; }
        // RBJ audio EQ cookbook
        static Coef peak (double f, double db, double q, double sr) noexcept
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w);
            return make (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        }
        static Coef shelf (double f, double db, bool high, double sr) noexcept
        {
            const double A = std::pow (10.0, db / 40.0), w = 2 * kPi * f / sr, c = std::cos (w);
            const double al = std::sin (w) / 2 * std::sqrt (2.0), sa = 2 * std::sqrt (A) * al;
            if (! high)
                return make (A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa),
                             (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
            return make (A * ((A + 1) + (A - 1) * c + sa), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sa),
                         (A + 1) - (A - 1) * c + sa, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sa);
        }
        static Coef lowpass (double f, double q, double sr) noexcept
        {
            const double w = 2 * kPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w);
            return make ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
        }
        static Coef highpass (double f, double q, double sr) noexcept
        {
            const double w = 2 * kPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w);
            return make ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        double magDb (double hz, double rate) const noexcept
        {
            const double w = 2 * kPi * hz / rate;
            const double cr = b0 + b1 * std::cos (w) + b2 * std::cos (2 * w), ci = -(b1 * std::sin (w) + b2 * std::sin (2 * w));
            const double dr = 1 + a1 * std::cos (w) + a2 * std::cos (2 * w), di = -(a1 * std::sin (w) + a2 * std::sin (2 * w));
            return 10.0 * std::log10 ((cr * cr + ci * ci) / std::max (1.0e-30, dr * dr + di * di));
        }
    };

    struct Bq
    {
        Coef c; double s1 = 0, s2 = 0;
        void clear() noexcept { s1 = s2 = 0; }
        inline double run (double x) noexcept
        {
            const double y = c.b0 * x + s1;
            s1 = c.b1 * x - c.a1 * y + s2;
            s2 = c.b2 * x - c.a2 * y;
            if (! std::isfinite (s1) || ! std::isfinite (s2)) { s1 = s2 = 0; return 0.0; }
            return y;
        }
    };

    static void design (const Def& d, double sr, Coef* c) noexcept
    {
        const double ny = sr * 0.45;
        c[0] = Coef::shelf (std::min ((double) d.lsHz, ny), d.lsDb, false, sr);
        c[1] = Coef::peak (std::min ((double) d.b1Hz, ny), d.b1Db, d.b1Q, sr);
        c[2] = Coef::peak (std::min ((double) d.b2Hz, ny), d.b2Db, d.b2Q, sr);
        c[3] = Coef::shelf (std::min ((double) d.hsHz, ny), d.hsDb, true, sr);
        c[4] = d.hpHz > 0 ? Coef::highpass (d.hpHz, 0.70710678, sr) : Coef();
    }

    struct Chan
    {
        Bq eq[5], ess;
        double up[kPhase * 2] = {};     // the last base samples (twice: no wrap)
        int uw = 0;
        double dn[kTaps * 2] = {};      // the last 4x samples, shaped
        int dw = 0;
        double dc = 0.0, dcIn = 0.0;
        void clear() noexcept
        {
            for (auto& b : eq) b.clear();
            ess.clear();
            std::memset (up, 0, sizeof (up)); std::memset (dn, 0, sizeof (dn)); uw = dw = 0; dc = dcIn = 0.0;
        }
        inline double saturate (const StyleCharacter& o, double x, double g) noexcept
        {
            uw = (uw == 0) ? kPhase - 1 : uw - 1;
            up[uw] = x; up[uw + kPhase] = x;
            const double d = o.cur.drive, b = o.cur.bias;
            const double tb = std::tanh (d * b), norm = d * (1.0 - tb * tb);
            double y = 0.0;
            for (int p = 0; p < kOver; ++p)
            {
                // the 4x sample p of this base sample
                double z = 0.0;
                const double* h = o.poly[p];
                for (int j = 0; j < kPhase; ++j) z += h[j] * up[uw + j];
                z *= kOver;
                if (d > 1.0e-4)
                {
                    const double u = z * g;
                    z = (std::tanh (d * (u + b)) - tb) / norm / g;
                }
                dw = (dw == 0) ? kTaps - 1 : dw - 1;
                dn[dw] = z; dn[dw + kTaps] = z;
                // kept: the 4x sample on this base sample's own time (p = 0),
                // so the delay is a whole number of base samples
                if (p == 0)
                    for (int j = 0; j < kTaps; ++j) y += o.proto[j] * dn[dw + j];
            }
            // the bias's offset away (10 Hz)
            dc += o.dcK * (y - dc);
            return d > 1.0e-4 && b != 0.0 ? y - dc : y;
        }
    };

    void designProto() noexcept
    {
        // windowed sinc at a quarter of the 4x rate's Nyquist, Kaiser beta 8, unity DC gain
        const double beta = 8.0, c = 0.5 / kOver;
        double sum = 0.0;
        for (int i = 0; i < kTaps; ++i)
        {
            const double m = i - (kTaps - 1) / 2.0;
            const double s = m == 0 ? 2 * c : std::sin (2 * kPi * c * m) / (kPi * m);
            const double r = 2.0 * i / (kTaps - 1) - 1.0;
            proto[i] = s * bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / bessel0 (beta);
            sum += proto[i];
        }
        for (int i = 0; i < kTaps; ++i) proto[i] /= sum;
        for (int p = 0; p < kOver; ++p)
            for (int j = 0; j < kPhase; ++j)
            {
                const int t = j * kOver + p;
                poly[p][j] = t < kTaps ? proto[t] : 0.0;
            }
    }

    static double bessel0 (double x) noexcept
    {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; }
        return s;
    }

    void controlTick() noexcept
    {
        const Def t = scaled (uStyle.load(), uStrength.load());
        const double k = snap ? 1.0 : parK;
        auto go = [k] (float& v, float to) { v += (float) (k * (to - v)); };
        go (cur.hpHz, t.hpHz); go (cur.lsHz, t.lsHz); go (cur.lsDb, t.lsDb);
        go (cur.b1Hz, t.b1Hz); go (cur.b1Db, t.b1Db); go (cur.b1Q, t.b1Q);
        go (cur.b2Hz, t.b2Hz); go (cur.b2Db, t.b2Db); go (cur.b2Q, t.b2Q);
        go (cur.hsHz, t.hsHz); go (cur.hsDb, t.hsDb);
        go (cur.drive, t.drive); go (cur.bias, t.bias); go (cur.bassHarm, t.bassHarm);
        go (cur.deEssDb, t.deEssDb); go (cur.width, t.width);
        hpOn = t.hpHz > 0 || cur.hpHz > 1.0f;
        Coef c[5]; design (cur, sr, c);
        for (auto& x : ch) for (int i = 0; i < 5; ++i) x.eq[i].c = c[i];
        // de-esser: how far the sibilant band (5-10 kHz) stands out over the
        // voice's own body (1-4 kHz) - more than -3 dB of it is a sibilant
        if (cur.deEssDb > 0.01f)
        {
            const double rel = 10.0 * std::log10 ((eBand + 1.0e-12) / (eFull + 1.0e-12));
            const double want = std::min ((double) cur.deEssDb, std::max (0.0, (rel + 3.0) * 0.75));
            deEss += (want > deEss ? 0.5 : 0.1) * (want - deEss);
            const Coef e = Coef::peak (std::min (7000.0, sr * 0.45), -deEss, 1.2, sr);
            for (auto& x : ch) x.ess.c = e;
        }
        else deEss = 0.0;
        mDeEss.store ((float) deEss);
        // width: backs off before the side would outweigh the mid (8:10)
        double w = cur.width;
        if (w > 1.0) w = std::min (w, std::max (1.0, std::sqrt (0.8 * em / std::max (es, 1.0e-12))));
        wNow = snap ? w : wNow + parK * (w - wNow);
        mWidth.store ((float) wNow);
        snap = false;
    }

    inline void meter (float l, float r) noexcept
    {
        pl += (double) l * l; pr += (double) r * r; plr += (double) l * r;
        if (++pn < piece) return;
        if (pl > 1.0e-6 * piece && pr > 1.0e-6 * piece)
        {
            const double c = plr / std::sqrt (pl * pr);
            if (c < corrLow) { corrLow = c; mCorr.store ((float) c); }
        }
        pl = pr = plr = 0.0; pn = 0;
    }

    static float clamp01 (float v) noexcept { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
    static float clean (float v) noexcept { return std::isfinite (v) ? std::min (16.0f, std::max (-16.0f, v)) : 0.0f; }

    double sr = 48000.0;
    double proto[kTaps] = {};
    double poly[kOver][kPhase] = {};
    Chan ch[2];
    Bq sHi[2], bLo[2], bHi[2], sib[2], voc[2];
    Def cur = styleDef (0);
    bool hpOn = false, snap = true;
    int tick = 0, piece = 4800, pn = 0;
    double envK = 0, atkK = 0, relK = 0, dcK = 0, parK = 0;
    double env = 1.0e-4, eBand = 1.0e-9, eFull = 1.0e-9, em = 1.0e-9, es = 1.0e-9;
    double deEss = 0.0, wNow = 1.0, corrLow = 1.0, pl = 0, pr = 0, plr = 0;
    float delay[kLatency][2] = {};
    int dw = 0;
    std::atomic<int> uStyle { 0 };
    std::atomic<float> uStrength { 1.0f };
    std::atomic<bool> uBypass { false };
    std::atomic<float> mDeEss { 0.0f }, mCorr { 1.0f }, mWidth { 1.0f };
};

} // namespace korgus
