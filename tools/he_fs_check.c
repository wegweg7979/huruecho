/* huruecho high-fs buffer check.
 *
 * Includes the DSP source (like huruverb's hv_fs_check) so the static
 * spring/wow tables are visible, then checks at every supported rate that
 * the head delays land at the same millisecond times (not the same sample
 * counts), that the longest delay plus wow headroom fits HE_MAX_DELAY at
 * 192 kHz, that the spring/allpass delays fit their rings, and that the
 * output stays finite. */
#include "huruecho_dsp.c"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static double peak_ms_at(const HePreset *p, int fs, double want_ms,
                         double win_ms, int nseconds_x100)
{
    HeState *st = (HeState *)malloc(sizeof(HeState));
    if (!st) return -1.0;
    if (he_init(st, fs, 2) != 0) { free(st); return -1.0; }
    he_apply(st, p);
    int n = fs * nseconds_x100 / 100;
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    if (!buf) { free(st); return -1.0; }
    buf[0] = buf[1] = 1.0f;
    he_process(st, buf, n);
    int lo = (int)((want_ms - win_ms) * (double)fs / 1000.0);
    int hi = (int)((want_ms + win_ms) * (double)fs / 1000.0);
    if (lo < 0) lo = 0;
    if (hi > n) hi = n;
    double best = -1.0;
    int bi = lo;
    int finite = 1;
    for (int i = 0; i < n; ++i) {
        if (!isfinite(buf[2 * i]) || !isfinite(buf[2 * i + 1])) finite = 0;
        if (i >= lo && i < hi) {
            double v = fabs((double)buf[2 * i]);
            if (v > best) { best = v; bi = i; }
        }
    }
    free(buf);
    free(st);
    if (!finite) return -1.0;
    return (double)bi * 1000.0 / (double)fs;
}

int main(void)
{
    int fail = 0;
    printf("sizeof(HeState) = %zu bytes (HE_TAPE_RING %d, HE_MAX_DELAY %d)\n",
           sizeof(HeState), HE_TAPE_RING, HE_MAX_DELAY);

    double longest_192k = (double)he_head_ms(3, 0.0f) * 192000.0 / 1000.0;
    double wow_peak = 0.0;
    for (int k = 0; k < HE_WOW_OSC; ++k) wow_peak += kWowAmp[k];
    double longest_mod = longest_192k * (1.0 + wow_peak);
    printf("192k longest head delay %.0f samples (+wow peak %.0f) vs HE_MAX_DELAY %d\n",
           longest_192k, longest_mod, HE_MAX_DELAY);
    if (!(longest_mod < HE_MAX_DELAY && HE_MAX_DELAY < HE_TAPE_RING)) {
        printf("FAIL HE_MAX_DELAY does not cover the longest modulated delay at 192k\n");
        fail = 1;
    }

    /* Spring/allpass rings at 192 kHz. */
    {
        HeState *st = (HeState *)malloc(sizeof(HeState));
        if (!st || he_init(st, 192000, 2) != 0) {
            printf("FAIL he_init(192k)\n");
            return 1;
        }
        int max_spring = 0, max_ap = 0;
        for (int c = 0; c < 2; ++c)
            for (int sp = 0; sp < HE_REVERB_SPRINGS; ++sp) {
                if (st->spring_delay[c][sp] > max_spring) max_spring = st->spring_delay[c][sp];
                for (int k = 0; k < HE_AP_STAGES; ++k)
                    if (st->ap_delay[c][sp][k] > max_ap) max_ap = st->ap_delay[c][sp][k];
            }
        printf("192k max spring delay %d / HE_SPRING_RING %d; max allpass %d / HE_AP_RING %d\n",
               max_spring, HE_SPRING_RING, max_ap, HE_AP_RING);
        if (max_spring >= HE_SPRING_RING || max_ap >= HE_AP_RING) {
            printf("FAIL spring/allpass delay exceeds its ring\n");
            fail = 1;
        }
        free(st);
    }

    static const int rates[4] = { 44100, 48000, 96000, 192000 };
    for (int r = 0; r < 4; ++r) {
        int fs = rates[r];
        HePreset p;
        he_preset_default(&p);
        p.mode = 1;
        p.repeat_rate = 1.0f;
        p.intensity = 0.0f;
        p.echo_vol = 1.0f;
        p.reverb_vol = 0.0f;
        p.wow = 0.0f;
        p.drive = 0.0f;
        p.bass = 0.5f;
        p.treble = 0.5f;
        p.input_db = 0.0f;
        p.output_db = 0.0f;
        double m1 = peak_ms_at(&p, fs, 69.0, 15.0, 30);
        printf("fs %d: head1 (rr=1) want 69 ms, measured %.2f ms\n", fs, m1);
        if (!(m1 > 0 && fabs(m1 - 69.0) <= 69.0 * 0.03)) {
            printf("FAIL head1 delay at fs %d (or non-finite output)\n", fs);
            fail = 1;
        }
        p.mode = 3;
        p.repeat_rate = 0.0f;
        double m3 = peak_ms_at(&p, fs, 489.0, 30.0, 65);
        printf("fs %d: head3 (rr=0) want 489 ms, measured %.2f ms\n", fs, m3);
        if (!(m3 > 0 && fabs(m3 - 489.0) <= 489.0 * 0.03)) {
            printf("FAIL head3 delay at fs %d (or non-finite output)\n", fs);
            fail = 1;
        }
    }

    printf("%s\n", fail ? "FAIL fs/buffer check" : "PASS fs/buffer check");
    return fail ? 1 : 0;
}
