/* huruecho_dsp.c - RE-201-style tape echo + 3-spring reverb core, pure C.
 *
 * Per channel: input gain -> (a) tape record saturator fed by the input
 * plus Intensity feedback from the filtered echo, written into a tape
 * ring read back by three playback heads (mode gains slewed, wow &
 * flutter on the read delays) -> fixed tape loss (1-pole LP/HP), Bass
 * and Treble shelves (echo path only); and (b) the spring tank, input
 * post input-gain / pre-tape. Output is the untouched dry input plus
 * Echo Volume x echo plus Reverb Volume x (mode-gated) springs, through
 * the output gain.
 */
#include "huruecho_dsp.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double clampd(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/* ---- biquads (double coefficients, double state) --------------------------- */
static void bq_identity(HeBqC *c)
{
    c->b0 = 1; c->b1 = 0; c->b2 = 0; c->a1 = 0; c->a2 = 0;
}

static void bq_norm(HeBqC *c, double b0, double b1, double b2,
                    double a0, double a1, double a2)
{
    c->b0 = b0 / a0; c->b1 = b1 / a0; c->b2 = b2 / a0;
    c->a1 = a1 / a0; c->a2 = a2 / a0;
}

static void bq_shelf(HeBqC *c, double fc, double q, double gain_db, int fs, int high)
{
    if (fabs(gain_db) < 1e-9) { bq_identity(c); return; }
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double A = pow(10.0, gain_db / 40.0);
    double alpha = sn / (2.0 * clampd(q, 0.05, 50.0));
    double sqA = sqrt(A);
    double b0, b1, b2, a0, a1, a2;
    if (!high) {
        b0 = A * ((A + 1) - (A - 1) * cs + 2 * sqA * alpha);
        b1 = 2 * A * ((A - 1) - (A + 1) * cs);
        b2 = A * ((A + 1) - (A - 1) * cs - 2 * sqA * alpha);
        a0 = (A + 1) + (A - 1) * cs + 2 * sqA * alpha;
        a1 = -2 * ((A - 1) + (A + 1) * cs);
        a2 = (A + 1) + (A - 1) * cs - 2 * sqA * alpha;
    } else {
        b0 = A * ((A + 1) + (A - 1) * cs + 2 * sqA * alpha);
        b1 = -2 * A * ((A - 1) + (A + 1) * cs);
        b2 = A * ((A + 1) + (A - 1) * cs - 2 * sqA * alpha);
        a0 = (A + 1) - (A - 1) * cs + 2 * sqA * alpha;
        a1 = 2 * ((A - 1) - (A + 1) * cs);
        a2 = (A + 1) - (A - 1) * cs - 2 * sqA * alpha;
    }
    bq_norm(c, b0, b1, b2, a0, a1, a2);
}

static void bq_hp(HeBqC *c, double fc, double q, int fs)
{
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double alpha = sn / (2.0 * q);
    bq_norm(c, (1 + cs) * 0.5, -(1 + cs), (1 + cs) * 0.5,
            1 + alpha, -2 * cs, 1 - alpha);
}

static void bq_lp(HeBqC *c, double fc, double q, int fs)
{
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double alpha = sn / (2.0 * q);
    bq_norm(c, (1 - cs) * 0.5, 1 - cs, (1 - cs) * 0.5,
            1 + alpha, -2 * cs, 1 - alpha);
}

static inline double bq_tick(const HeBqC *c, HeBqS *s, double x)
{
    double y = c->b0 * x + s->z1;
    s->z1 = c->b1 * x - c->a1 * y + s->z2;
    s->z2 = c->b2 * x - c->a2 * y;
    return y;
}

static void bq_slew(HeBqC *d, const HeBqC *t, float a)
{
    d->b0 += (t->b0 - d->b0) * a;
    d->b1 += (t->b1 - d->b1) * a;
    d->b2 += (t->b2 - d->b2) * a;
    d->a1 += (t->a1 - d->a1) * a;
    d->a2 += (t->a2 - d->a2) * a;
}

/* ---- tuning constants ------------------------------------------------------ */
/* Spring main delays (ms) at 48 kHz, per channel: the right channel set is
 * shifted a few percent so reverb is not mono. */
static const double kSpringMs[2][HE_REVERB_SPRINGS] = {
    { 24.0, 31.0, 39.0 },
    { 25.8, 29.9, 41.3 },
};
static const double kSpringFactor[HE_REVERB_SPRINGS] = { 1.0, 1.13, 0.87 };
/* Dispersive allpass delays (samples at 48 kHz), growing per stage. */
static const double kApBase[HE_AP_STAGES] = { 9, 13, 19, 27, 35, 47, 61, 79 };
static const double kApMag[HE_AP_STAGES] = { 0.58, 0.50, 0.64, 0.54, 0.68, 0.56, 0.62, 0.52 };
static const double kApChanFactor[2] = { 1.0, 0.93 };
static const double kSpringLoopG[HE_REVERB_SPRINGS] = { 0.89, 0.875, 0.86 };
static const double kSpringInj[2][HE_REVERB_SPRINGS] = {
    {  0.65, -0.55,  0.50 },
    { -0.55,  0.60, -0.50 },
};
static const double kSpringOutG[HE_REVERB_SPRINGS] = { 1.10, 0.90, 0.80 };

/* Wow (two slow sines, ~0.55/0.83 Hz) + flutter (~6.5/8.7 Hz).
 * Amplitudes are fractional delay deviations at wow = 1. */
static const double kWowFreq[HE_WOW_OSC] = { 0.55, 0.83, 6.5, 8.7 };
static const double kWowAmp[HE_WOW_OSC] = { 0.0042, 0.0018, 0.0007, 0.00035 };
static const double kWowPhase[HE_WOW_OSC] = { 0.0, 1.3, 0.4, 2.1 };
#define HE_WOW_CHAN_PHASE 1.7

int he_init(HeState *s, int fs, int ch)
{
    if (!s) return -1;
    if (fs != 44100 && fs != 48000 && fs != 96000 && fs != 192000) return -1;
    if (ch < 1 || ch > 2) return -1;
    memset(s, 0, sizeof(*s));
    s->fs = fs;
    s->ch = ch;

    s->tape_lp_a = 1.0 - exp(-2.0 * M_PI * 7000.0 / (double)fs);
    s->tape_hp_a = 1.0 - exp(-2.0 * M_PI * 45.0 / (double)fs);
    /* Delay lengths slew per sample over ~20 ms (like huruverb's line
     * delays): on top of the ~10 ms preset blend this keeps a Repeat Rate
     * drag from zippering the read positions. */
    s->delay_lp = 1.0 - exp(-1.0 / (0.020 * (double)fs));
    s->gain_lp = 1.0 - exp(-1.0 / (0.005 * (double)fs));

    bq_identity(&s->bass_c);
    bq_identity(&s->treble_c);
    bq_identity(&s->bass_tgt);
    bq_identity(&s->treble_tgt);

    /* Springs: loop filters HP ~250 Hz + LP ~5 kHz, fixed per fs. */
    bq_hp(&s->spring_hp_c, 250.0, 0.7071, fs);
    bq_lp(&s->spring_lp_c, 5000.0, 0.7071, fs);
    for (int sp = 0; sp < HE_REVERB_SPRINGS; ++sp) {
        s->spring_loop_g[sp] = kSpringLoopG[sp];
        s->spring_out_g[sp] = kSpringOutG[sp];
        for (int c = 0; c < 2; ++c) {
            s->spring_inj[c][sp] = kSpringInj[c][sp];
            int d = (int)(kSpringMs[c][sp] * (double)fs / 1000.0 + 0.5);
            if (d < 16) d = 16;
            if (d > HE_SPRING_RING - 16) d = HE_SPRING_RING - 16;
            s->spring_delay[c][sp] = d;
            for (int k = 0; k < HE_AP_STAGES; ++k) {
                double dd = kApBase[k] * ((double)fs / 48000.0)
                          * kApChanFactor[c] * kSpringFactor[sp];
                int ad = (int)(dd + 0.5);
                if (ad < 5) ad = 5;
                if (ad > HE_AP_RING - 16) ad = HE_AP_RING - 16;
                s->ap_delay[c][sp][k] = ad;
            }
        }
    }
    for (int k = 0; k < HE_AP_STAGES; ++k)
        s->ap_g[k] = (k & 1) ? -kApMag[k] : kApMag[k];

    /* Wow phasors: continuous phase, L/R offset by a fixed phase. */
    for (int k = 0; k < HE_WOW_OSC; ++k) {
        double w = 2.0 * M_PI * kWowFreq[k] / (double)fs;
        s->wow_cre[k] = cos(w);
        s->wow_cim[k] = sin(w);
        s->wow_amp[k] = kWowAmp[k];
        for (int c = 0; c < 2; ++c) {
            double ph = kWowPhase[k] + (c ? HE_WOW_CHAN_PHASE : 0.0);
            s->wow_re[c][k] = cos(ph);
            s->wow_im[c][k] = sin(ph);
        }
    }

    HePreset def;
    he_preset_default(&def);
    he_apply(s, &def);
    s->rt_ready = 0; /* first he_apply_rt after init applies instantly */
    return 0;
}

/* ---- parameter smoothing --------------------------------------------------- */
#define HE_CTRL 32

static void he_blend_preset(HePreset *d, const HePreset *s, float a)
{
    if (a <= 0.0f) return;
    if (a >= 1.0f) { *d = *s; return; }
#define BL(f) d->f = d->f + (s->f - d->f) * a
    BL(repeat_rate); BL(intensity); BL(bass); BL(treble);
    BL(echo_vol); BL(reverb_vol); BL(wow); BL(drive);
    BL(input_db); BL(output_db);
    d->mode = (a > 0.5f ? s->mode : d->mode);
#undef BL
}

static int he_preset_converged(const HePreset *d, const HePreset *t)
{
    if (d->mode != t->mode) return 0;
    if (fabsf(d->repeat_rate - t->repeat_rate) > 1e-4f ||
        fabsf(d->intensity - t->intensity) > 1e-4f ||
        fabsf(d->bass - t->bass) > 1e-4f ||
        fabsf(d->treble - t->treble) > 1e-4f ||
        fabsf(d->echo_vol - t->echo_vol) > 1e-4f ||
        fabsf(d->reverb_vol - t->reverb_vol) > 1e-4f ||
        fabsf(d->wow - t->wow) > 1e-4f ||
        fabsf(d->drive - t->drive) > 1e-4f ||
        fabsf(d->input_db - t->input_db) > 1e-4f ||
        fabsf(d->output_db - t->output_db) > 1e-4f)
        return 0;
    return 1;
}

static void he_update_targets(HeState *s, const HePreset *p)
{
    for (int h = 0; h < HE_HEADS; ++h)
        s->tgt_delay[h] = (double)he_head_ms(h + 1, p->repeat_rate)
                        * (double)s->fs / 1000.0;
    int heads[HE_HEADS];
    int rev = he_mode_heads(p->mode, heads);
    for (int h = 0; h < HE_HEADS; ++h)
        s->head_gain_tgt[h] = heads[h] ? 1.0 : 0.0;
    s->reverb_gate_tgt = rev ? 1.0 : 0.0;
}

static void he_design_shelves(HeState *s, const HePreset *p,
                              HeBqC *bass, HeBqC *treble)
{
    bq_shelf(bass, 250.0, 0.7071, ((double)p->bass - 0.5) * 24.0, s->fs, 0);
    bq_shelf(treble, 3000.0, 0.7071, ((double)p->treble - 0.5) * 24.0, s->fs, 1);
}

static void he_control_update(HeState *s)
{
    /* Blend the preset over ~10 ms, then slew the shelf coefficients over
     * ~5 ms. Head gains, the reverb gate and the delay lengths slew per
     * sample in the process loop, so no control-chunk step can click. */
    float a = (float)(1.0 - exp(-HE_CTRL / (0.010 * (double)s->fs)));
    he_blend_preset(&s->cur, &s->tgt, a);
    he_update_targets(s, &s->cur);
    he_design_shelves(s, &s->cur, &s->bass_tgt, &s->treble_tgt);
    float ac = (float)(1.0 - exp(-HE_CTRL / (0.005 * (double)s->fs)));
    bq_slew(&s->bass_c, &s->bass_tgt, ac);
    bq_slew(&s->treble_c, &s->treble_tgt, ac);

    if (he_preset_converged(&s->cur, &s->tgt)) {
        s->cur = s->tgt;
        he_update_targets(s, &s->cur);
        he_design_shelves(s, &s->cur, &s->bass_c, &s->treble_c);
        s->bass_tgt = s->bass_c;
        s->treble_tgt = s->treble_c;
        s->rt_active = 0;
    }
}

void he_apply(HeState *s, const HePreset *in)
{
    HePreset p = *in;
    he_preset_clamp(&p);
    s->cur = p;
    s->tgt = p;
    he_update_targets(s, &p);
    for (int h = 0; h < HE_HEADS; ++h) {
        s->cur_delay[h] = s->tgt_delay[h];
        s->head_gain[h] = s->head_gain_tgt[h];
    }
    s->reverb_gate = s->reverb_gate_tgt;
    s->echo_vol_s = p.echo_vol;
    s->reverb_vol_s = p.reverb_vol;
    he_design_shelves(s, &p, &s->bass_c, &s->treble_c);
    s->bass_tgt = s->bass_c;
    s->treble_tgt = s->treble_c;
    s->rt_ready = 1;
    s->rt_active = 0;
}

void he_apply_rt(HeState *s, const HePreset *in)
{
    HePreset p = *in;
    he_preset_clamp(&p);
    if (!s->rt_ready) { he_apply(s, &p); return; } /* first apply: instant, like the CLI */
    s->tgt = p;
    s->rt_active = 1;
}

/* ---- process ----------------------------------------------------------------- */
static inline double tape_read(const float *buf, double pos)
{
    const long long mask = HE_TAPE_RING - 1;
    double fl = floor(pos);
    long long i0 = (long long)fl;
    double f = pos - fl;
    double p0 = buf[(i0 - 1) & mask];
    double p1 = buf[i0 & mask];
    double p2 = buf[(i0 + 1) & mask];
    double p3 = buf[(i0 + 2) & mask];
    double f2 = f * f, f3 = f2 * f;
    /* Catmull-Rom cubic Hermite */
    return 0.5 * ((2.0 * p1) + (-p0 + p2) * f
                + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * f2
                + (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * f3);
}

static void he_process_chunk(HeState *s, float *buf, int frames);

void he_process(HeState *s, float *buf, int frames)
{
    if (!s || !buf || frames <= 0) return;
    /* Process in control-rate chunks so a pending preset change is applied
     * between chunks, not once per host block. */
    int done = 0;
    while (done < frames) {
        int n = frames - done;
        if (n > HE_CTRL) n = HE_CTRL;
        if (s->rt_active) he_control_update(s);
        he_process_chunk(s, buf + 2 * done, n);
        done += n;
    }
}

static void he_process_chunk(HeState *s, float *buf, int frames)
{
    const HePreset *p = &s->cur;
    const double in_gain = pow(10.0, (double)p->input_db / 20.0);
    const double out_gain = pow(10.0, (double)p->output_db / 20.0);
    const double fb_gain = (double)p->intensity * 1.12;
    const double sat_g = 0.7 + 5.3 * (double)p->drive;
    const double wow_depth = (double)p->wow;
    const double tape_lp_a = s->tape_lp_a;
    const double tape_hp_a = s->tape_hp_a;
    const HeBqC bass_c = s->bass_c;
    const HeBqC treble_c = s->treble_c;
    const HeBqC spring_hp_c = s->spring_hp_c;
    const HeBqC spring_lp_c = s->spring_lp_c;
    const double delay_lp = s->delay_lp;
    const double gain_lp = s->gain_lp;
    const int spring_mask = HE_SPRING_RING - 1;
    const int ap_mask = HE_AP_RING - 1;
    const int tape_mask = HE_TAPE_RING - 1;

    for (int n = 0; n < frames; ++n) {
        /* Per-sample slews: delay lengths (~20 ms), head gains / reverb
         * gate / volumes (~5 ms). At an instant apply every current value
         * already equals its target, so these add exactly zero. */
        for (int h = 0; h < HE_HEADS; ++h) {
            s->cur_delay[h] += (s->tgt_delay[h] - s->cur_delay[h]) * delay_lp;
            s->head_gain[h] += (s->head_gain_tgt[h] - s->head_gain[h]) * gain_lp;
        }
        s->reverb_gate += (s->reverb_gate_tgt - s->reverb_gate) * gain_lp;
        s->echo_vol_s += ((double)p->echo_vol - s->echo_vol_s) * gain_lp;
        s->reverb_vol_s += ((double)p->reverb_vol - s->reverb_vol_s) * gain_lp;

        /* Wow & flutter phasors (continuous phase accumulation). */
        double mod[2];
        for (int c = 0; c < 2; ++c) {
            double m = 0.0;
            for (int k = 0; k < HE_WOW_OSC; ++k) {
                double re = s->wow_re[c][k], im = s->wow_im[c][k];
                double nre = re * s->wow_cre[k] - im * s->wow_cim[k];
                double nim = re * s->wow_cim[k] + im * s->wow_cre[k];
                s->wow_re[c][k] = nre;
                s->wow_im[c][k] = nim;
                m += s->wow_amp[k] * nre;
            }
            mod[c] = m;
        }
        if (++s->wow_renorm >= 1024.0) {
            s->wow_renorm = 0;
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < HE_WOW_OSC; ++k) {
                    double re = s->wow_re[c][k], im = s->wow_im[c][k];
                    double mag2 = re * re + im * im;
                    if (mag2 > 1e-12) {
                        double inv = 1.0 / sqrt(mag2);
                        s->wow_re[c][k] = re * inv;
                        s->wow_im[c][k] = im * inv;
                    }
                }
        }

        double x[2], echo_out[2], spring_out[2];
        for (int c = 0; c < 2; ++c) {
            double in = buf[2 * n + c];
            if (!isfinite(in)) in = 0.0;
            x[c] = in * in_gain;
        }

        /* Spring tank (always running; the mode gate is applied at out). */
        for (int c = 0; c < 2; ++c) {
            double sum = 0.0;
            for (int sp = 0; sp < HE_REVERB_SPRINGS; ++sp) {
                int pos = s->spring_pos[c][sp];
                double v = s->spring[c][sp][(pos - s->spring_delay[c][sp]) & spring_mask];
                double sgn = ((c + sp) & 1) ? -1.0 : 1.0;
                for (int k = 0; k < HE_AP_STAGES; ++k) {
                    double g = s->ap_g[k] * sgn;
                    int apos = s->ap_pos[c][sp][k];
                    double delayed = s->apbuf[c][sp][k][(apos - s->ap_delay[c][sp][k]) & ap_mask];
                    double out = -g * v + delayed;
                    double wb = v + g * out;
                    if (!isfinite(wb) || !isfinite(out)) {
                        wb = 0.0;
                        out = 0.0;
                        memset(s->apbuf[c][sp][k], 0, sizeof(s->apbuf[c][sp][k]));
                    }
                    s->apbuf[c][sp][k][apos & ap_mask] = (float)wb;
                    s->ap_pos[c][sp][k] = apos + 1;
                    v = out;
                }
                if (!isfinite(v)) {
                    v = 0.0;
                    memset(s->spring[c][sp], 0, sizeof(s->spring[c][sp]));
                    s->spring_hp_s[c][sp].z1 = s->spring_hp_s[c][sp].z2 = 0.0;
                    s->spring_lp_s[c][sp].z1 = s->spring_lp_s[c][sp].z2 = 0.0;
                }
                double lf = bq_tick(&spring_lp_c, &s->spring_lp_s[c][sp],
                                    bq_tick(&spring_hp_c, &s->spring_hp_s[c][sp], v));
                /* Output tap after the loop filter: the first blob is
                 * already band-limited, so the measured decay is the
                 * loop-gain decay rather than out-of-band energy dying. */
                sum += s->spring_out_g[sp] * lf;
                if (!isfinite(lf)) {
                    lf = 0.0;
                    s->spring_hp_s[c][sp].z1 = s->spring_hp_s[c][sp].z2 = 0.0;
                    s->spring_lp_s[c][sp].z1 = s->spring_lp_s[c][sp].z2 = 0.0;
                }
                double w = s->spring_inj[c][sp] * x[c] + s->spring_loop_g[sp] * lf;
                if (!isfinite(w)) {
                    w = 0.0;
                    memset(s->spring[c][sp], 0, sizeof(s->spring[c][sp]));
                }
                s->spring[c][sp][pos & spring_mask] = (float)w;
                s->spring_pos[c][sp] = pos + 1;
            }
            spring_out[c] = sum;
        }

        /* Tape path per channel. Heads are read before this sample is
         * recorded, so the shortest possible echo is one sample late. */
        for (int c = 0; c < 2; ++c) {
            double head_sum = 0.0;
            double wob = 1.0 + wow_depth * mod[c];
            for (int h = 0; h < HE_HEADS; ++h) {
                double D = clampd(s->cur_delay[h] * wob, 1.0, (double)HE_MAX_DELAY);
                double rd = tape_read(s->tape[c], (double)s->tape_pos[c] - D);
                if (!isfinite(rd)) rd = 0.0;
                head_sum += s->head_gain[h] * rd;
            }
            /* Fixed tape loss, then the echo-only Bass/Treble shelves. */
            double e = head_sum;
            s->tape_lp_s[c] += tape_lp_a * (e - s->tape_lp_s[c]);
            e = s->tape_lp_s[c];
            s->tape_hp_s[c] += tape_hp_a * (e - s->tape_hp_s[c]);
            e -= s->tape_hp_s[c];
            e = bq_tick(&bass_c, &s->bass_s[c], e);
            e = bq_tick(&treble_c, &s->treble_s[c], e);
            if (!isfinite(e)) {
                e = 0.0;
                s->tape_lp_s[c] = s->tape_hp_s[c] = 0.0;
                s->bass_s[c].z1 = s->bass_s[c].z2 = 0.0;
                s->treble_s[c].z1 = s->treble_s[c].z2 = 0.0;
            }
            echo_out[c] = e;

            double rec = x[c] + fb_gain * e;
            double write = tanh(rec * sat_g) / sat_g;
            if (!isfinite(write)) write = 0.0;
            s->tape[c][s->tape_pos[c] & tape_mask] = (float)write;
            s->tape_pos[c]++;
        }

        for (int c = 0; c < 2; ++c) {
            double o = (x[c] + s->echo_vol_s * echo_out[c]
                      + s->reverb_gate * s->reverb_vol_s * spring_out[c]) * out_gain;
            if (!isfinite(o)) o = 0.0;
            buf[2 * n + c] = (float)o;
        }
    }
}
