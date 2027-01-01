/* he_smooth_check.c - live-parameter click / convergence test.
 *
 * A 220 Hz tone runs into echo+reverb. One parameter is stepped at a time
 * through he_apply_rt (repeat_rate, mode, echo_vol, intensity). The max
 * sample-to-sample delta in a window starting AT the step sample is
 * compared with the settled max delta just before the step: a click-free
 * change keeps the ratio below 4. Each case also proves the parameter
 * actually changed (impulse timing / level probes with the stepped
 * preset), and a separate retarget-mid-blend run proves he_apply_rt keeps
 * converging to the newest target rather than stopping after one step.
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
#define BLK 512
#define N (FS * 2)
#define STEP_FRAME (47 * BLK)  /* ~0.501 s, on a block boundary so the step fires */
#define PRE_WIN (FS / 10)      /* 100 ms settled window before the step */
#define POST_WIN 2048          /* ~43 ms starting at the step sample */

static int fails, checks;
static void check(int cond, const char *what)
{
    ++checks;
    printf("%s  %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) fails++;
}

static void base_preset(HePreset *p)
{
    he_preset_default(p);
    p->mode = 7;
    p->repeat_rate = 0.5f;
    p->intensity = 0.3f;
    p->bass = 0.5f;
    p->treble = 0.5f;
    p->echo_vol = 0.3f;
    p->reverb_vol = 0.4f;
    p->wow = 0.35f;
    p->drive = 0.35f;
    p->input_db = 0.0f;
    p->output_db = 0.0f;
}

static HeState *new_state(const HePreset *p)
{
    HeState *st = (HeState *)malloc(sizeof(HeState));
    if (!st) { perror("malloc"); exit(2); }
    if (he_init(st, FS, 2) != 0) { fprintf(stderr, "he_init failed\n"); exit(2); }
    he_apply_rt(st, p); /* first call after init: instant, like the CLI */
    return st;
}

static void fill_tone(float *buf, int n)
{
    for (int i = 0; i < n; ++i) {
        double v = 0.20 * sin(2.0 * M_PI * 220.0 * (double)i / FS);
        buf[2 * i] = (float)v;
        buf[2 * i + 1] = (float)v;
    }
}

static double max_adj(const float *buf, int start, int len)
{
    double m = 0.0;
    for (int i = start; i < start + len; ++i) {
        for (int c = 0; c < 2; ++c) {
            double d = fabs((double)buf[2 * i + c] - (double)buf[2 * (i - 1) + c]);
            if (d > m) m = d;
        }
    }
    return m;
}

static double rms_db(const float *buf, int start, int len)
{
    double s = 0.0;
    for (int i = 0; i < start + len; ++i) {
        if (i < start) continue;
        double v = buf[2 * i];
        s += v * v;
    }
    return 10.0 * log10(s / len + 1e-30);
}

static int finite_from(const float *buf, int frame, int n)
{
    for (int i = 2 * frame; i < 2 * n; ++i)
        if (!isfinite(buf[i])) return 0;
    return 1;
}

/* Run the tone through init -> (at STEP_FRAME) step via he_apply_rt. */
static float *run_tone_case(const HePreset *init, const HePreset *step,
                            double *pre_max, double *post_max, double *pre_rms,
                            double *post_rms)
{
    float *out = (float *)malloc(sizeof(float) * 2 * N);
    if (!out) { perror("malloc"); exit(2); }
    fill_tone(out, N);
    HeState *st = new_state(init);
    int pos = 0, stepped = 0;
    while (pos < N) {
        int b = N - pos;
        if (b > BLK) b = BLK;
        if (!stepped && pos >= STEP_FRAME) { he_apply_rt(st, step); stepped = 1; }
        he_process(st, out + 2 * pos, b);
        pos += b;
    }
    free(st);
    *pre_max = max_adj(out, STEP_FRAME - PRE_WIN, PRE_WIN);
    *post_max = max_adj(out, STEP_FRAME, POST_WIN);
    *pre_rms = rms_db(out, STEP_FRAME - PRE_WIN, PRE_WIN);
    *post_rms = rms_db(out, N - FS / 5, FS / 5);
    return out;
}

/* ---- changed-parameter probes (fresh instant states, impulse input) ------ */
static float *render_impulse(const HePreset *p, int n)
{
    HeState *st = (HeState *)malloc(sizeof(HeState));
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    if (!st || !buf) { perror("malloc"); exit(2); }
    if (he_init(st, FS, 2) != 0) { exit(2); }
    he_apply(st, p);
    buf[0] = buf[1] = 1.0f;
    he_process(st, buf, n);
    free(st);
    return buf;
}

static double peak_ms(const float *buf, int n, double ms_lo, double ms_hi, int *idx)
{
    int lo = (int)(ms_lo * FS / 1000.0);
    int hi = (int)(ms_hi * FS / 1000.0);
    if (lo < 0) lo = 0;
    if (hi > n) hi = n;
    double best = -1.0;
    int bi = lo;
    for (int i = lo; i < hi; ++i) {
        double v = fabs((double)buf[2 * i]);
        if (v > best) { best = v; bi = i; }
    }
    if (idx) *idx = bi;
    return best;
}

static int prove_rr(const HePreset *init, const HePreset *step)
{
    /* Clean first-head timing probe at both repeat rates. */
    double times[2];
    const HePreset *src[2] = { init, step };
    for (int v = 0; v < 2; ++v) {
        HePreset p = *src[v];
        p.mode = 1;
        p.intensity = 0.0f;
        p.echo_vol = 1.0f;
        p.reverb_vol = 0.0f;
        p.wow = 0.0f;
        p.drive = 0.0f;
        float *out = render_impulse(&p, FS / 2);
        int idx = -1;
        peak_ms(out, FS / 2, 40, 220, &idx);
        times[v] = (double)idx * 1000.0 / FS;
        free(out);
    }
    double want0 = he_head_ms(1, init->repeat_rate);
    double want1 = he_head_ms(1, step->repeat_rate);
    printf("     rr probe: h1 %.2f ms (want %.1f) -> %.2f ms (want %.1f)\n",
           times[0], want0, times[1], want1);
    return fabs(times[0] - want0) <= 3.0 && fabs(times[1] - want1) <= 3.0 &&
           fabs(times[1] - times[0]) > 10.0;
}

static int prove_mode(const HePreset *init, const HePreset *step)
{
    /* Mode 11 adds a reverb tail after the last head; mode 1 has none. */
    double tails[2];
    const HePreset *src[2] = { init, step };
    for (int v = 0; v < 2; ++v) {
        HePreset p = *src[v];
        p.intensity = 0.0f;
        p.echo_vol = 1.0f;
        p.reverb_vol = 1.0f;
        p.wow = 0.0f;
        p.drive = 0.0f;
        const int n = FS;
        float *out = render_impulse(&p, n);
        int from = (int)(0.450 * FS), to = (int)(0.750 * FS);
        double e = 0.0;
        for (int i = from; i < to; ++i) {
            double x = out[2 * i];
            e += x * x;
        }
        tails[v] = sqrt(e / (double)(to - from));
        free(out);
    }
    printf("     mode probe: tail rms mode1 %.3g -> mode11 %.3g\n", tails[0], tails[1]);
    return tails[1] > tails[0] * 10.0 && tails[1] > 5e-4;
}

static int prove_echo_vol(const HePreset *init, const HePreset *step)
{
    double peaks[2];
    const HePreset *src[2] = { init, step };
    for (int v = 0; v < 2; ++v) {
        HePreset p = *src[v];
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.intensity = 0.0f;
        p.reverb_vol = 0.0f;
        p.wow = 0.0f;
        p.drive = 0.0f;
        float *out = render_impulse(&p, FS / 2);
        peaks[v] = peak_ms(out, FS / 2, 59, 79, NULL);
        free(out);
    }
    double db = 20.0 * log10(peaks[1] / (peaks[0] + 1e-30));
    double want = 20.0 * log10((double)step->echo_vol / (double)init->echo_vol);
    printf("     echo_vol probe: first echo %.3f -> %.3f (%+.2f dB, want %+.2f)\n",
           peaks[0], peaks[1], db, want);
    return fabs(db - want) < 0.5;
}

static int prove_intensity(const HePreset *init, const HePreset *step)
{
    double thirds[2];
    const HePreset *src[2] = { init, step };
    for (int v = 0; v < 2; ++v) {
        HePreset p = *src[v];
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.echo_vol = 1.0f;
        p.reverb_vol = 0.0f;
        p.wow = 0.0f;
        p.drive = 0.0f;
        float *out = render_impulse(&p, FS / 2);
        thirds[v] = peak_ms(out, FS / 2, 197, 217, NULL);
        free(out);
    }
    printf("     intensity probe: 3rd repeat %.3f -> %.3f\n", thirds[0], thirds[1]);
    return thirds[1] > thirds[0] * 2.0 && thirds[1] > 0.01;
}

/* ---- cases ------------------------------------------------------------------ */
static void run_case(const char *name, const HePreset *init, const HePreset *step,
                     int (*prove)(const HePreset *, const HePreset *))
{
    double pre_max, post_max, pre_rms, post_rms;
    float *out = run_tone_case(init, step, &pre_max, &post_max, &pre_rms, &post_rms);
    double ratio = pre_max > 0.0 ? post_max / pre_max : 0.0;
    int finite = finite_from(out, STEP_FRAME, N);
    printf("%-28s pre_max=%.4f post_max=%.4f ratio=%.2f  rms %+.1f -> %+.1f dB  finite=%d\n",
           name, pre_max, post_max, ratio, pre_rms, post_rms, finite);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: no click at the step (ratio < 4), post-step finite", name);
    check(ratio < 4.0 && finite, msg);
    int changed = prove(init, step);
    snprintf(msg, sizeof(msg), "%s: parameter actually changed", name);
    check(changed, msg);
    free(out);
}

static void test_convergence(void)
{
    printf("== he_apply_rt convergence (retarget mid-blend)\n");
    HePreset p;
    base_preset(&p);
    p.mode = 7;
    p.echo_vol = 0.5f;
    p.reverb_vol = 0.4f;
    p.output_db = 0.0f;

    const int total = FS * 3 / 2;
    float *out = (float *)malloc(sizeof(float) * 2 * total);
    if (!out) { perror("malloc"); exit(2); }
    fill_tone(out, total);
    HeState *st = new_state(&p);

    const int step1 = STEP_FRAME;
    const int step2 = step1 + 3 * BLK; /* retarget ~32 ms later, mid-blend */
    int pos = 0, did1 = 0, did2 = 0;
    while (pos < total) {
        int b = total - pos;
        if (b > BLK) b = BLK;
        if (!did1 && pos >= step1) {
            HePreset q = p;
            q.output_db = -9.0f;
            he_apply_rt(st, &q);
            did1 = 1;
        }
        if (!did2 && pos >= step2) {
            HePreset q = p;
            q.output_db = -18.0f; /* newest target wins */
            he_apply_rt(st, &q);
            did2 = 1;
        }
        he_process(st, out + 2 * pos, b);
        pos += b;
    }
    free(st);

    double before = rms_db(out, step1 - FS / 5, FS / 5);
    double mid = rms_db(out, step1 + FS / 20, FS / 10);          /* just after steps */
    double w1 = rms_db(out, step2 + FS * 3 / 10, FS / 5);        /* settled window 1 */
    double w2 = rms_db(out, total - FS / 5, FS / 5);             /* settled window 2 */
    printf("     rms before %+.2f dB, just-after %+.2f dB, settled %+.2f -> %+.2f dB (want -18 rel)\n",
           before, mid, w1, w2);
    check(fabs(mid - before) > 3.0, "output changes after he_apply_rt");
    check(fabs(w1 - w2) < 1.5, "he_apply_rt converges (settled windows agree)");
    check(fabs((w2 - before) + 18.0) < 1.5,
          "he_apply_rt converges to the newest target (-18 dB), not the first step");
    check(finite_from(out, 0, total), "convergence run finite");
    free(out);
}

int main(void)
{
    printf("== he_apply_rt click test (220 Hz tone, echo+reverb)\n");
    {
        HePreset a, b;
        base_preset(&a);
        b = a;
        b.repeat_rate = 0.9f;
        run_case("repeat_rate 0.5 -> 0.9", &a, &b, prove_rr);
    }
    {
        HePreset a, b;
        base_preset(&a);
        a.mode = 1;
        a.echo_vol = 0.5f;
        a.reverb_vol = 0.5f;
        a.intensity = 0.0f;
        b = a;
        b.mode = 11;
        run_case("mode 1 -> 11", &a, &b, prove_mode);
    }
    {
        HePreset a, b;
        base_preset(&a);
        b = a;
        b.echo_vol = 0.9f;
        run_case("echo_vol 0.3 -> 0.9", &a, &b, prove_echo_vol);
    }
    {
        HePreset a, b;
        base_preset(&a);
        b = a;
        b.intensity = 0.8f;
        run_case("intensity 0.3 -> 0.8", &a, &b, prove_intensity);
    }
    test_convergence();
    printf("\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
