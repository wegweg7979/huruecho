/* echo_harness.c - numeric verification of the huruecho tape-echo core.
 *
 * Measures head delays and mode combinations, repeat-rate ratio, Intensity
 * repeats and self-oscillation, Bass/Treble echo-tone response at 100 Hz /
 * 5 kHz, wow & flutter delay wobble, tape-drive harmonics, dry identity,
 * spring-reverb T60/density, volume scaling and 10 s extreme stability
 * instead of listening. Prints PASS/FAIL measurements and fails on bounds.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "huruecho_dsp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 48000

static int fails, checks;
static void check(int cond, const char *what)
{
    ++checks;
    printf("%s  %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) fails++;
}

static int ms2samp(double ms) { return (int)(ms * (double)FS / 1000.0 + 0.5); }

/* Clean measurement preset: one thing at a time is turned on by each test. */
static void clean(HePreset *p)
{
    he_preset_default(p);
    p->mode = 1;
    p->repeat_rate = 1.0f;
    p->intensity = 0.0f;
    p->bass = 0.5f;
    p->treble = 0.5f;
    p->echo_vol = 1.0f;
    p->reverb_vol = 0.0f;
    p->wow = 0.0f;
    p->drive = 0.0f;
    p->input_db = 0.0f;
    p->output_db = 0.0f;
}

static float *render(const HePreset *p, const float *in, int n)
{
    HeState *st = (HeState *)malloc(sizeof(HeState));
    float *buf = (float *)malloc(sizeof(float) * 2 * (size_t)n);
    if (!st || !buf) { fprintf(stderr, "oom\n"); exit(2); }
    memcpy(buf, in, sizeof(float) * 2 * (size_t)n);
    if (he_init(st, FS, 2) != 0) { fprintf(stderr, "he_init failed\n"); exit(2); }
    he_apply(st, p);
    he_process(st, buf, n);
    free(st);
    return buf;
}

static float *impulse_buf(int n)
{
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    if (!buf) { fprintf(stderr, "oom\n"); exit(2); }
    buf[0] = buf[1] = 1.0f;
    return buf;
}

/* Peak |sample| in [from,to) samples on one channel; index via *idx. */
static double peak_in(const float *buf, int from, int to, int ch, int *idx)
{
    double best = -1.0;
    int bi = from;
    if (from < 0) from = 0;
    for (int i = from; i < to; ++i) {
        double v = fabs((double)buf[2 * i + ch]);
        if (v > best) { best = v; bi = i; }
    }
    if (idx) *idx = bi;
    return best;
}

static double rms_range(const float *buf, const float *ref, int from, int to, int ch)
{
    double e = 0.0;
    for (int i = from; i < to; ++i) {
        double v = (double)buf[2 * i + ch] - (ref ? (double)ref[2 * i + ch] : 0.0);
        e += v * v;
    }
    return sqrt(e / (double)(to - from));
}

static int all_finite(const float *buf, int n)
{
    for (int i = 0; i < 2 * n; ++i)
        if (!isfinite(buf[i])) return 0;
    return 1;
}

/* T60 by fitting the dB decay envelope (20 ms energy blocks) between -5 and
 * -25 dB of the peak (same estimator as huruverb's harness). */
static double t60_of(const float *buf, int n, int ch)
{
    const int blk = 960; /* 20 ms */
    int nb = n / blk;
    if (nb < 8) return 0.0;
    double *env = (double *)malloc(sizeof(double) * (size_t)nb);
    for (int b = 0; b < nb; ++b) {
        double e = 0.0;
        for (int i = 0; i < blk; ++i) {
            double v = buf[2 * (b * blk + i) + ch];
            e += v * v;
        }
        env[b] = e;
    }
    int bmax = 0;
    for (int b = 1; b < nb; ++b) if (env[b] > env[bmax]) bmax = b;
    double ep = env[bmax];
    if (ep <= 0.0) { free(env); return 0.0; }
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    int cnt = 0;
    for (int b = bmax; b < nb; ++b) {
        double db = 10.0 * log10((env[b] + 1e-300) / ep);
        if (db < -60.0) break;
        if (db <= -5.0 && db >= -25.0) {
            double t = (b + 0.5) * (double)blk / FS;
            sx += t; sy += db; sxx += t * t; sxy += t * db; cnt++;
        }
    }
    free(env);
    if (cnt < 4) return 0.0;
    double den = cnt * sxx - sx * sx;
    if (fabs(den) < 1e-12) return 0.0;
    double slope = (cnt * sxy - sx * sy) / den; /* dB per second (negative) */
    if (slope >= -1e-4) return 0.0;
    return 60.0 / (-slope);
}

/* Single-frequency DFT magnitude (dB) of the echo tap (out - in), left. */
static double dft_tap_db(const float *out, const float *in, int start, int len, double f)
{
    double sr = 0.0, si = 0.0;
    double w = 2.0 * M_PI * f / FS;
    double cw = cos(w), sw = sin(w);
    double cr = 1.0, ci = 0.0;
    for (int i = 0; i < len; ++i) {
        double x = (double)out[2 * (start + i)] - (double)in[2 * (start + i)];
        sr += x * cr;
        si += x * ci;
        double nr = cr * cw - ci * sw;
        ci = cr * sw + ci * cw;
        cr = nr;
    }
    return 20.0 * log10(sqrt(sr * sr + si * si) + 1e-30);
}

static float *sine_buf(double freq, double amp, int n)
{
    float *buf = (float *)malloc(sizeof(float) * 2 * (size_t)n);
    if (!buf) { fprintf(stderr, "oom\n"); exit(2); }
    for (int i = 0; i < n; ++i) {
        float v = (float)(amp * sin(2.0 * M_PI * freq * (double)i / FS));
        buf[2 * i] = v;
        buf[2 * i + 1] = v;
    }
    return buf;
}

/* ---- mode table / API ---------------------------------------------------- */
static void test_mode_table(void)
{
    printf("== mode table\n");
    static const int want_heads[12][3] = {
        {1,0,0},{0,1,0},{0,0,1},{0,1,1},{1,0,0},{0,1,0},
        {0,0,1},{1,1,0},{0,1,1},{1,0,1},{1,1,1},{0,0,0}
    };
    int ok = 1;
    for (int m = 1; m <= 12; ++m) {
        int heads[3] = { -1, -1, -1 };
        int rev = he_mode_heads(m, heads);
        if (heads[0] != want_heads[m - 1][0] || heads[1] != want_heads[m - 1][1] ||
            heads[2] != want_heads[m - 1][2] || rev != (m >= 5 ? 1 : 0))
            ok = 0;
    }
    check(ok, "he_mode_heads matches the RE-201 mode table (reverb from mode 5)");
    check(he_default_mode() == 7, "he_default_mode() == 7");
    check(!strcmp(he_mode_name(1), "1 · head 1") &&
          !strcmp(he_mode_name(4), "4 · heads 2+3") &&
          !strcmp(he_mode_name(5), "5 · head 1 + reverb") &&
          !strcmp(he_mode_name(11), "11 · heads 1+2+3 + reverb") &&
          !strcmp(he_mode_name(12), "12 · reverb only"),
          "he_mode_name examples");
    check(fabsf(he_head_ms(1, 0.0f) - 177.0f) < 0.01f &&
          fabsf(he_head_ms(1, 1.0f) - 69.0f) < 0.01f &&
          fabsf(he_head_ms(2, 0.0f) - 337.0f) < 0.01f &&
          fabsf(he_head_ms(2, 1.0f) - 131.0f) < 0.01f &&
          fabsf(he_head_ms(3, 0.0f) - 489.0f) < 0.01f &&
          fabsf(he_head_ms(3, 1.0f) - 189.0f) < 0.01f,
          "he_head_ms endpoints 177..69 / 337..131 / 489..189");
    {
        HeState *st = (HeState *)malloc(sizeof(HeState));
        if (!st) { fprintf(stderr, "oom\n"); exit(2); }
        check(he_init(st, 48000, 2) == 0, "he_init(48000, 2) ok");
        check(he_init(st, 0, 2) != 0 && he_init(st, 12345, 2) != 0,
              "he_init rejects bad fs");
        check(he_init(st, 48000, 0) != 0 && he_init(st, 48000, 3) != 0,
              "he_init rejects bad ch");
        free(st);
    }
}

/* ---- 1+3. head delays and repeat-rate ratio ------------------------------ */
static double g_h1_rr0_ms, g_h1_rr1_ms;

static void test_head_delays(void)
{
    printf("== head delays (modes 1/2/3, rr 0 and 1)\n");
    const int n = ms2samp(700);
    float *imp = impulse_buf(n);
    const float rrs[2] = { 1.0f, 0.0f };
    for (int r = 0; r < 2; ++r) {
        for (int mode = 1; mode <= 3; ++mode) {
            HePreset p;
            clean(&p);
            p.mode = mode;
            p.repeat_rate = rrs[r];
            float *out = render(&p, imp, n);
            double want = he_head_ms(mode, rrs[r]);
            int ok = 1;
            double meas[2];
            for (int c = 0; c < 2; ++c) {
                int idx = -1;
                peak_in(out, ms2samp(want - 15), ms2samp(want + 15), c, &idx);
                meas[c] = (double)idx * 1000.0 / FS;
                if (fabs(meas[c] - want) > 3.0) ok = 0;
            }
            printf("     mode %d rr %.1f: head %d want %.0f ms, measured L %.2f ms R %.2f ms\n",
                   mode, (double)rrs[r], mode, want, meas[0], meas[1]);
            char msg[128];
            snprintf(msg, sizeof(msg), "mode %d rr %.1f first echo within +/-3 ms of %.0f ms (both channels)",
                     mode, (double)rrs[r], want);
            check(ok, msg);
            if (mode == 1 && rrs[r] == 0.0f) g_h1_rr0_ms = meas[0];
            if (mode == 1 && rrs[r] == 1.0f) g_h1_rr1_ms = meas[0];
            free(out);
        }
    }
    free(imp);
    double ratio = g_h1_rr0_ms / g_h1_rr1_ms;
    double want_ratio = 177.0 / 69.0;
    printf("     h1 delay ratio rr0/rr1 %.3f (want %.3f +/-5%%)\n", ratio, want_ratio);
    check(fabs(ratio / want_ratio - 1.0) < 0.05, "repeat-rate ratio h1(rr0)/h1(rr1) ~= 177/69");
}

/* ---- 2. mode head combos / reverb gating --------------------------------- */
static void test_modes(void)
{
    printf("== mode head combos and reverb gating\n");
    const int n = ms2samp(1000);
    float *imp = impulse_buf(n);

    /* mode 4: heads 2+3 at rr 0.5 (234 / 339 ms) */
    {
        HePreset p;
        clean(&p);
        p.mode = 4;
        p.repeat_rate = 0.5f;
        float *out = render(&p, imp, n);
        double a2 = peak_in(out, ms2samp(224), ms2samp(244), 0, NULL);
        double a3 = peak_in(out, ms2samp(329), ms2samp(349), 0, NULL);
        printf("     mode 4: h2 peak %.3f, h3 peak %.3f\n", a2, a3);
        check(a2 > 0.1 && a3 > 0.1, "mode 4 has both h2 and h3 peaks");
        free(out);
    }
    /* mode 11: all three heads (123 / 234 / 339 ms) */
    {
        HePreset p;
        clean(&p);
        p.mode = 11;
        p.repeat_rate = 0.5f;
        float *out = render(&p, imp, n);
        double a1 = peak_in(out, ms2samp(113), ms2samp(133), 0, NULL);
        double a2 = peak_in(out, ms2samp(224), ms2samp(244), 0, NULL);
        double a3 = peak_in(out, ms2samp(329), ms2samp(349), 0, NULL);
        printf("     mode 11: h1 %.3f h2 %.3f h3 %.3f\n", a1, a2, a3);
        check(a1 > 0.1 && a2 > 0.1 && a3 > 0.1, "mode 11 has h1, h2 and h3 peaks");
        free(out);
    }
    /* modes 1-4: no reverb tail even with reverb_vol = 1. Tail = peak after
     * 50 ms relative to the dry impulse peak. */
    {
        int ok = 1;
        for (int mode = 1; mode <= 4; ++mode) {
            HePreset p;
            clean(&p);
            p.mode = mode;
            p.repeat_rate = 0.5f;
            p.echo_vol = 0.0f;
            p.reverb_vol = 1.0f;
            float *out = render(&p, imp, n);
            double dry = peak_in(out, 0, n, 0, NULL);
            double tail = peak_in(out, ms2samp(50), n, 0, NULL);
            double tailr = peak_in(out, ms2samp(50), n, 1, NULL);
            if (tailr > tail) tail = tailr;
            double drel = 20.0 * log10(tail / (dry + 1e-30) + 1e-30);
            printf("     mode %d: dry %.3f, tail after 50 ms %.3g (%.1f dB rel)\n",
                   mode, dry, tail, drel);
            if (!(drel < -60.0)) ok = 0;
            free(out);
        }
        check(ok, "modes 1-4 have no reverb tail (reverb_vol=1, echo_vol=0)");
    }
    /* modes 5-11: an echo peak and a reverb tail (tail measured after the
     * last head delay, and only with reverb_vol up). */
    {
        int ok_echo = 1, ok_rev = 1;
        for (int mode = 5; mode <= 11; ++mode) {
            HePreset p;
            clean(&p);
            p.mode = mode;
            p.repeat_rate = 0.5f;
            p.echo_vol = 1.0f;
            p.reverb_vol = 1.0f;
            float *out = render(&p, imp, n);
            int heads[3];
            he_mode_heads(mode, heads);
            int first_head = heads[0] ? 1 : (heads[1] ? 2 : 3);
            double want = he_head_ms(first_head, 0.5f);
            double pk = peak_in(out, ms2samp(want - 10), ms2samp(want + 10), 0, NULL);
            if (!(pk > 0.1)) ok_echo = 0;
            double last_ms = 0.0;
            for (int h = 0; h < 3; ++h)
                if (heads[h]) last_ms = he_head_ms(h + 1, 0.5f);
            int t0 = ms2samp(last_ms + 60);
            int t1 = t0 + ms2samp(250);
            double rms_rev = rms_range(out, NULL, t0, t1, 0);
            p.reverb_vol = 0.0f;
            float *dry = render(&p, imp, n);
            double rms_no = rms_range(dry, NULL, t0, t1, 0);
            printf("     mode %d: first-head peak %.3f, tail rms %.3g (reverb) vs %.3g (no reverb)\n",
                   mode, pk, rms_rev, rms_no);
            if (!(rms_rev > rms_no * 10.0 && rms_rev > 1e-4)) ok_rev = 0;
            free(out);
            free(dry);
        }
        check(ok_echo, "modes 5-11 have echo peaks");
        check(ok_rev, "modes 5-11 have a reverb tail after the last head");
    }
    /* mode 12: no echo peak in 40..520 ms, but a reverb tail. */
    {
        HePreset p;
        clean(&p);
        p.mode = 12;
        p.repeat_rate = 0.5f;
        p.echo_vol = 1.0f;
        p.reverb_vol = 1.0f;
        float *out = render(&p, imp, n);
        double pk = peak_in(out, ms2samp(40), ms2samp(520), 0, NULL);
        double pkr = peak_in(out, ms2samp(40), ms2samp(520), 1, NULL);
        if (pkr > pk) pk = pkr;
        double tail_rms = rms_range(out, NULL, ms2samp(60), ms2samp(310), 0);
        printf("     mode 12: max in 40..520 ms %.3f, tail rms %.3g\n", pk, tail_rms);
        check(pk < 0.2, "mode 12 has no echo peak (40..520 ms window)");
        check(tail_rms > 5e-4, "mode 12 has a reverb tail");
        free(out);
        p.reverb_vol = 0.0f;
        out = render(&p, imp, n);
        pk = peak_in(out, ms2samp(40), ms2samp(520), 0, NULL);
        printf("     mode 12 reverb_vol=0: max in 40..520 ms %.3g\n", pk);
        check(pk < 1e-4, "mode 12 with reverb_vol=0 is silent after the dry impulse (no heads)");
        free(out);
    }
    free(imp);
}

/* ---- 4. intensity ---------------------------------------------------------- */
static void test_intensity(void)
{
    printf("== intensity / feedback\n");
    const int n = ms2samp(700);
    float *imp = impulse_buf(n);
    const double first_ms = 69.0;

    HePreset p;
    clean(&p);
    p.mode = 1;
    p.repeat_rate = 1.0f;
    double first_pk = 0.0;
    {
        float *out = render(&p, imp, n); /* intensity 0 */
        first_pk = peak_in(out, ms2samp(first_ms - 10), ms2samp(first_ms + 10), 0, NULL);
        double second = peak_in(out, ms2samp(2 * first_ms - 10), ms2samp(2 * first_ms + 10), 0, NULL);
        double rel = 20.0 * log10(second / (first_pk + 1e-30) + 1e-30);
        printf("     intensity 0: first %.3f, second %.3g (%.1f dB rel)\n", first_pk, second, rel);
        check(rel < -60.0, "intensity 0: no second repeat (< -60 dB rel first)");
        free(out);
    }
    {
        p.intensity = 0.6f;
        float *out = render(&p, imp, n);
        double third = peak_in(out, ms2samp(3 * first_ms - 10), ms2samp(3 * first_ms + 10), 0, NULL);
        double rel = 20.0 * log10(third / (first_pk + 1e-30) + 1e-30);
        printf("     intensity 0.6: third %.3f (%.1f dB rel first)\n", third, rel);
        check(rel > -40.0, "intensity 0.6: third repeat present (> -40 dB rel first)");
        free(out);
    }
    free(imp);

    /* Self-oscillation: short burst, then silence; the loop must still be
     * ringing at 2.5-3 s, bounded and finite. */
    {
        const int bn = FS * 3;
        float *buf = (float *)calloc((size_t)bn * 2, sizeof(float));
        if (!buf) { fprintf(stderr, "oom\n"); exit(2); }
        for (int i = 0; i < FS / 10; ++i) { /* 100 ms burst */
            float v = (float)(0.5 * sin(2.0 * M_PI * 220.0 * (double)i / FS));
            buf[2 * i] = v;
            buf[2 * i + 1] = v;
        }
        clean(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.intensity = 1.0f;
        p.drive = 0.35f;
        float *out = render(&p, buf, bn);
        double rms = rms_range(out, NULL, ms2samp(2500), bn, 0);
        double rmsdb = 20.0 * log10(rms + 1e-30);
        double peak = 0.0;
        for (int i = 0; i < 2 * bn; ++i)
            if (fabs((double)out[i]) > peak) peak = fabs((double)out[i]);
        printf("     intensity 1 self-osc: rms 2.5-3 s %.1f dBFS, peak %.3f, finite %d\n",
               rmsdb, peak, all_finite(out, bn));
        check(rmsdb > -45.0 && peak < 1.5 && all_finite(out, bn),
              "intensity 1 self-oscillates, bounded and finite");
        free(buf);
        free(out);
    }
}

/* ---- 5. bass / treble ------------------------------------------------------ */
static double echo_tap_db(const HePreset *p, const float *in, int n, double freq)
{
    float *out = render(p, in, n);
    int from = FS;               /* settled second */
    int len = FS;                /* one second: integer cycles at 100 Hz / 5 kHz */
    double mag = dft_tap_db(out, in, from, len, freq);
    free(out);
    return mag;
}

static void test_tone(void)
{
    printf("== bass / treble echo tone\n");
    const int n = FS * 2;
    /* 100 Hz: bass sweep */
    {
        float *in = sine_buf(100.0, 0.5, n);
        HePreset p;
        clean(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        double lvl[3];
        const float vals[3] = { 0.0f, 0.5f, 1.0f };
        for (int v = 0; v < 3; ++v) {
            p.bass = vals[v];
            p.treble = 0.5f;
            lvl[v] = echo_tap_db(&p, in, n, 100.0);
        }
        double plus = lvl[2] - lvl[1];
        double minus = lvl[1] - lvl[0];
        printf("     100 Hz bass 0/0.5/1: %.1f / %.1f / %.1f dB (deltas %+.1f / %+.1f)\n",
               lvl[0], lvl[1], lvl[2], minus, plus);
        check(fabs(plus - 12.0) <= 2.0 && fabs(minus - 12.0) <= 2.0,
              "bass gives +/-12 dB at 100 Hz (+/-2 dB)");
        /* treble cross-effect at 100 Hz, and the neutral reference */
        p.bass = 0.5f;
        p.treble = 0.0f;
        double ct0 = echo_tap_db(&p, in, n, 100.0);
        p.treble = 1.0f;
        double ct1 = echo_tap_db(&p, in, n, 100.0);
        printf("     100 Hz treble cross (bass neutral): %+.2f dB, neutral cross-ref %.1f dB\n",
               ct1 - ct0, lvl[1]);
        check(fabs(ct1 - ct0) < 1.0, "treble cross-effect at 100 Hz < 1 dB");
        check(fabs(ct1 - lvl[1]) < 0.5 && fabs(ct0 - lvl[1]) < 0.5,
              "neutral (0.5) is the identity reference within 0.5 dB at 100 Hz");
        free(in);
    }
    /* 5 kHz: treble sweep */
    {
        float *in = sine_buf(5000.0, 0.5, n);
        HePreset p;
        clean(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        double lvl[3];
        const float vals[3] = { 0.0f, 0.5f, 1.0f };
        for (int v = 0; v < 3; ++v) {
            p.treble = vals[v];
            p.bass = 0.5f;
            lvl[v] = echo_tap_db(&p, in, n, 5000.0);
        }
        double plus = lvl[2] - lvl[1];
        double minus = lvl[1] - lvl[0];
        printf("     5 kHz treble 0/0.5/1: %.1f / %.1f / %.1f dB (deltas %+.1f / %+.1f)\n",
               lvl[0], lvl[1], lvl[2], minus, plus);
        check(fabs(plus - 12.0) <= 2.0 && fabs(minus - 12.0) <= 2.0,
              "treble gives +/-12 dB at 5 kHz (+/-2 dB)");
        p.treble = 0.5f;
        p.bass = 0.0f;
        double cb0 = echo_tap_db(&p, in, n, 5000.0);
        p.bass = 1.0f;
        double cb1 = echo_tap_db(&p, in, n, 5000.0);
        printf("     5 kHz bass cross (treble neutral): %+.2f dB, neutral cross-ref %.1f dB\n",
               cb1 - cb0, lvl[1]);
        check(fabs(cb1 - cb0) < 1.0, "bass cross-effect at 5 kHz < 1 dB");
        check(fabs(cb1 - lvl[1]) < 0.5 && fabs(cb0 - lvl[1]) < 0.5,
              "neutral (0.5) is the identity reference within 0.5 dB at 5 kHz");
        free(in);
    }
    /* dry unchanged by the echo EQ */
    {
        float *in = sine_buf(1000.0, 0.4, FS);
        HePreset p;
        clean(&p);
        p.echo_vol = 0.0f;
        p.reverb_vol = 0.0f;
        p.bass = 0.0f;
        p.treble = 1.0f;
        float *out = render(&p, in, FS);
        double maxd = 0.0;
        for (int i = 0; i < 2 * FS; ++i) {
            double d = fabs((double)out[i] - (double)in[i]);
            if (d > maxd) maxd = d;
        }
        printf("     dry only, bass=0 treble=1: max error %.3g\n", maxd);
        check(maxd < 1e-6, "dry component unchanged by bass/treble");
        free(in);
        free(out);
    }
}

/* ---- 6. wow & flutter ------------------------------------------------------ */
static double track_peaks(const HePreset *p, int ch, double *seq_ms, int nseq)
{
    const int spacing = ms2samp(250);
    const int total = spacing * nseq + ms2samp(250);
    float *buf = (float *)calloc((size_t)total * 2, sizeof(float));
    if (!buf) { fprintf(stderr, "oom\n"); exit(2); }
    for (int k = 0; k < nseq; ++k)
        buf[2 * (k * spacing)] = buf[2 * (k * spacing) + 1] = 1.0f;
    float *out = render(p, buf, total);
    free(buf);
    double want = he_head_ms(1, 0.0f); /* 177 ms at rr=0 */
    for (int k = 0; k < nseq; ++k) {
        int base = k * spacing;
        int idx = -1;
        peak_in(out, base + ms2samp(want - 12), base + ms2samp(want + 12), ch, &idx);
        /* parabolic sub-sample interpolation on magnitudes */
        double delta = 0.0;
        if (idx > 0 && idx + 1 < total) {
            double a = fabs((double)out[2 * (idx - 1) + ch]);
            double b = fabs((double)out[2 * idx + ch]);
            double c = fabs((double)out[2 * (idx + 1) + ch]);
            double den = a - 2.0 * b + c;
            if (fabs(den) > 1e-30) delta = 0.5 * (a - c) / den;
            if (delta > 1.0) delta = 1.0;
            if (delta < -1.0) delta = -1.0;
        }
        seq_ms[k] = ((double)(idx - base) + delta) * 1000.0 / FS;
    }
    free(out);
    double lo = seq_ms[0], hi = seq_ms[0];
    for (int k = 1; k < nseq; ++k) {
        if (seq_ms[k] < lo) lo = seq_ms[k];
        if (seq_ms[k] > hi) hi = seq_ms[k];
    }
    return hi - lo;
}

static void test_wow(void)
{
    printf("== wow & flutter\n");
    const int nseq = 8;
    double seqL[8], seqR[8];
    HePreset p;
    clean(&p);
    p.mode = 1;
    p.repeat_rate = 0.0f;
    p.wow = 1.0f;
    double spreadL = track_peaks(&p, 0, seqL, nseq);
    double spreadR = track_peaks(&p, 1, seqR, nseq);
    double maxdiff = 0.0;
    for (int k = 0; k < nseq; ++k) {
        double d = fabs(seqL[k] - seqR[k]);
        if (d > maxdiff) maxdiff = d;
    }
    printf("     wow=1: spread L %.3f ms R %.3f ms, max L/R wobble diff %.3f ms\n",
           spreadL, spreadR, maxdiff);
    printf("     L delays:");
    for (int k = 0; k < nseq; ++k) printf(" %.3f", seqL[k]);
    printf("\n     R delays:");
    for (int k = 0; k < nseq; ++k) printf(" %.3f", seqR[k]);
    printf("\n");
    check(spreadL >= 0.6 && spreadR >= 0.6, "wow=1 peak-to-peak delay spread >= 0.6 ms at rr=0");
    check(maxdiff > 0.1, "L/R wow wobble differs when wow > 0");

    p.wow = 0.0f;
    double spread0 = track_peaks(&p, 0, seqL, nseq);
    printf("     wow=0: spread L %.4f ms\n", spread0);
    check(spread0 <= 0.05, "wow=0 spread <= 0.05 ms");
}

/* ---- 7. drive -------------------------------------------------------------- */
static void test_drive(void)
{
    printf("== tape drive\n");
    const int n = FS * 2;
    float *in = sine_buf(1000.0, 0.4, n);
    double ratio[2];
    double peaks[2];
    for (int v = 0; v < 2; ++v) {
        HePreset p;
        clean(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.drive = v ? 1.0f : 0.0f;
        float *out = render(&p, in, n);
        double f1 = dft_tap_db(out, in, FS, FS, 1000.0);
        double f3 = dft_tap_db(out, in, FS, FS, 3000.0);
        ratio[v] = f3 - f1;
        int idx = -1;
        peaks[v] = peak_in(out, FS, n, 0, &idx);
        printf("     drive %.0f: echo tap 3rd/fund %.1f dB, peak %.3f\n", (double)v, ratio[v], peaks[v]);
        free(out);
    }
    printf("     3rd-harmonic rise drive 0->1: %+.1f dB\n", ratio[1] - ratio[0]);
    check(ratio[1] - ratio[0] >= 10.0, "drive=1 echo 3rd harmonic at least 10 dB above drive=0");
    check(peaks[0] < 2.0 && peaks[1] < 2.0, "drive peaks bounded");
    free(in);
}

/* ---- 8+10. dry identity and volumes --------------------------------------- */
static void test_dry_and_volumes(void)
{
    printf("== dry identity / volumes\n");
    const int n = FS;
    float *in = sine_buf(440.0, 0.3, n);
    for (int i = 0; i < n; ++i) /* add a little asymmetry/noise content */
        in[2 * i + 1] = (float)(0.3 * sin(2.0 * M_PI * 554.0 * (double)i / FS));
    {
        HePreset p;
        clean(&p);
        p.echo_vol = 0.0f;
        p.reverb_vol = 0.0f;
        float *out = render(&p, in, n);
        double maxd = 0.0;
        for (int i = 0; i < 2 * n; ++i) {
            double d = fabs((double)out[i] - (double)in[i]);
            if (d > maxd) maxd = d;
        }
        printf("     echo/reverb vol=0, gains 0 dB: max error %.3g\n", maxd);
        check(maxd < 1e-6, "dry identity: bit-exact passthrough at echo/reverb vol=0 (<1e-6)");
        free(out);

        p.output_db = -9.0f;
        out = render(&p, in, n);
        double rin = rms_range(in, NULL, 0, n, 0);
        double rout = rms_range(out, NULL, 0, n, 0);
        double db = 20.0 * log10(rout / (rin + 1e-30));
        printf("     output_db=-9: measured %+.3f dB\n", db);
        check(fabs(db + 9.0) <= 0.01, "output_db=-9 measures -9.0 +/-0.01 dB");
        free(out);
    }
    free(in);

    /* echo volume 1 vs 0.5 ~= 6 dB on the first echo peak */
    {
        float *imp = impulse_buf(ms2samp(400));
        HePreset p;
        clean(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.echo_vol = 1.0f;
        float *a = render(&p, imp, ms2samp(400));
        double pa = peak_in(a, ms2samp(59), ms2samp(79), 0, NULL);
        p.echo_vol = 0.5f;
        float *b = render(&p, imp, ms2samp(400));
        double pb = peak_in(b, ms2samp(59), ms2samp(79), 0, NULL);
        double db = 20.0 * log10(pa / (pb + 1e-30));
        printf("     echo_vol 1 vs 0.5: %.3f vs %.3f (%.2f dB)\n", pa, pb, db);
        check(fabs(db - 6.02) < 0.5, "echo_vol 1 vs 0.5 ~= 6 dB");
        free(a); free(b); free(imp);
    }
    /* reverb volume likewise on the mode-12 tail RMS */
    {
        float *imp = impulse_buf(ms2samp(800));
        HePreset p;
        clean(&p);
        p.mode = 12;
        p.echo_vol = 0.0f;
        p.reverb_vol = 1.0f;
        float *a = render(&p, imp, ms2samp(800));
        double ra = rms_range(a, NULL, ms2samp(50), ms2samp(500), 0);
        p.reverb_vol = 0.5f;
        float *b = render(&p, imp, ms2samp(800));
        double rb = rms_range(b, NULL, ms2samp(50), ms2samp(500), 0);
        double db = 20.0 * log10(ra / (rb + 1e-30));
        printf("     reverb_vol 1 vs 0.5: rms %.4g vs %.4g (%.2f dB)\n", ra, rb, db);
        check(fabs(db - 6.02) < 0.5, "reverb_vol 1 vs 0.5 ~= 6 dB");
        free(a); free(b); free(imp);
    }
}

/* ---- 9. spring reverb -------------------------------------------------------- */
static void test_reverb(void)
{
    printf("== spring reverb (mode 12)\n");
    const int n = FS * 4;
    float *imp = impulse_buf(n);
    HePreset p;
    clean(&p);
    p.mode = 12;
    p.echo_vol = 0.0f;
    p.reverb_vol = 1.0f;
    p.drive = 0.2f;
    float *out = render(&p, imp, n);
    double t60 = t60_of(out, n, 0);
    printf("     T60 (-5..-25 dB fit) %.2f s\n", t60);
    check(t60 >= 0.8 && t60 <= 3.0, "spring T60 between 0.8 s and 3.0 s");

    int dense = 0;
    int limit = ms2samp(100);
    for (int i = 0; i < limit; ++i) {
        if (fabs((double)out[2 * i]) > 1e-4) dense++;
        if (fabs((double)out[2 * i + 1]) > 1e-4) dense++;
    }
    printf("     dense tail: %d samples > 1e-4 in first 100 ms (of %d)\n", dense, 2 * limit);
    check(dense > 5000, "dense tail (> 5000 non-negligible samples in first 100 ms)");

    int diff_samples = 0;
    double maxdiff = 0.0;
    int upto = ms2samp(500);
    for (int i = ms2samp(20); i < upto; ++i) {
        double d = fabs((double)out[2 * i] - (double)out[2 * i + 1]);
        if (isnan(d)) d = 0.0;
        if (out[2 * i] != out[2 * i + 1]) diff_samples++;
        if (d > maxdiff) maxdiff = d;
    }
    printf("     L/R: %d differing samples in 20..500 ms, max diff %.4f\n", diff_samples, maxdiff);
    check(diff_samples > (upto - ms2samp(20)) / 2 && maxdiff > 1e-3, "L/R reverb not identical");
    check(all_finite(out, n), "reverb render finite");
    free(out);
    free(imp);
}

/* ---- 11. stability at extremes ---------------------------------------------- */
static void test_stability(void)
{
    printf("== stability sweep (10 s at extremes)\n");
    const int bn = FS * 10;
    float *buf = (float *)calloc((size_t)bn * 2, sizeof(float));
    if (!buf) { fprintf(stderr, "oom\n"); exit(2); }
    for (int i = 0; i < FS / 20; ++i) { /* 50 ms seeding burst, then silence */
        float v = (float)(0.01 * sin(2.0 * M_PI * 220.0 * (double)i / FS));
        buf[2 * i] = v;
        buf[2 * i + 1] = v;
    }
    /* Exactly the spec's enumerated extremes on top of the defaults
     * (echo_vol stays at the default 0.5, EQ neutral): at +24 dB out the
     * bounded self-oscillation alone peaks near the limit, so the test
     * pins everything else at default rather than stacking more gain. */
    HePreset p;
    he_preset_default(&p);
    p.mode = 11;
    p.intensity = 1.0f;
    p.drive = 1.0f;
    p.reverb_vol = 1.0f;
    p.input_db = 24.0f;
    p.output_db = 24.0f;
    float *out = render(&p, buf, bn);
    double peak = 0.0;
    int finite = 1;
    for (int i = 0; i < 2 * bn; ++i) {
        if (!isfinite(out[i])) finite = 0;
        double a = fabs((double)out[i]);
        if (a > peak) peak = a;
    }
    printf("     extremes 10 s: peak %.3f, finite %d\n", peak, finite);
    check(finite && peak < 8.0, "10 s at extremes: no NaN/Inf, peak < 8");
    free(buf);
    free(out);
}

int main(void)
{
    test_mode_table();
    test_head_delays();
    test_modes();
    test_intensity();
    test_tone();
    test_wow();
    test_drive();
    test_dry_and_volumes();
    test_reverb();
    test_stability();
    printf("\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
