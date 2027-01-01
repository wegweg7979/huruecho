/* huruecho_dsp.h - tape-echo DSP core (pure C, no dependencies).
 *
 * Clean-room Roland RE-201 Space Echo-style tape echo with spring reverb:
 * a mono-style tape loop per channel (one record head, three playback
 * heads), the 12-way RE-201 mode selector, Repeat Rate (tape speed),
 * Intensity (feedback to self-oscillation), Bass/Treble echo tone, Echo and
 * Reverb volumes, wow & flutter, tape record saturation and a 3-spring
 * reverb tank. Two independent channel transports with different wow LFO
 * and spring phases keep stereo sources stereo and give mono a subtle
 * spread.
 */
#ifndef HURUECHO_DSP_H
#define HURUECHO_DSP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HE_MODES        12
#define HE_HEADS        3
#define HE_MAX_DELAY    110000   /* samples: 489 ms @192k + wow headroom (0.57 s @192k) */
#define HE_REVERB_SPRINGS 3

typedef struct {
    int   mode;          /* 1..12 (RE-201 mode selector position) */
    float repeat_rate;   /* 0..1: 0 = slow/long (177/337/489 ms), 1 = fast/short (69/131/189 ms) */
    float intensity;     /* 0..1: feedback; self-oscillates above ~0.89 */
    float bass;          /* 0..1: 0.5 neutral, +/-12 dB low shelf @ 250 Hz (echo only) */
    float treble;        /* 0..1: 0.5 neutral, +/-12 dB high shelf @ 3 kHz (echo only) */
    float echo_vol;      /* 0..1 */
    float reverb_vol;    /* 0..1 */
    float wow;           /* 0..1: wow & flutter depth */
    float drive;         /* 0..1: tape record saturation */
    float input_db;      /* -24..24 */
    float output_db;     /* -24..24 */
} HePreset;

/* ---- biquads (double coefficients even in the float audio path) ---- */
typedef struct { double b0, b1, b2, a1, a2; } HeBqC;
typedef struct { double z1, z2; } HeBqS;

#define HE_TAPE_RING   131072  /* power of two > HE_MAX_DELAY, mask-indexed */
#define HE_SPRING_RING 16384   /* longest spring delay fits at 192 kHz */
#define HE_AP_STAGES   8
#define HE_AP_RING     4096    /* longest allpass delay fits at 192 kHz */
#define HE_WOW_OSC     4       /* wow/flutter oscillators per channel */

typedef struct {
    int fs, ch;
    HePreset cur;

    /* real-time smoothing: target preset, blended at the control rate */
    HePreset tgt;
    int rt_ready;
    int rt_active;

    /* echo tone shelves: current coefficients slewed toward targets that
     * are re-designed from the blended preset every control chunk */
    HeBqC bass_c, treble_c;
    HeBqC bass_tgt, treble_tgt;
    HeBqS bass_s[2], treble_s[2];

    /* fixed tape loss: 1-pole LP ~7 kHz and HP ~45 Hz, double state */
    double tape_lp_a, tape_hp_a;
    double tape_lp_s[2], tape_hp_s[2];

    /* tape rings: one write pointer per channel, three fractional reads */
    float tape[2][HE_TAPE_RING];
    long long tape_pos[2];
    double cur_delay[HE_HEADS];       /* nominal samples, slewed per sample */
    double tgt_delay[HE_HEADS];
    double delay_lp;                  /* per-sample one-pole coefficient */
    double head_gain[HE_HEADS];       /* per-sample slewed mode head gains */
    double head_gain_tgt[HE_HEADS];
    double gain_lp;                   /* ~5 ms one-pole, per sample */
    double reverb_gate, reverb_gate_tgt;

    /* per-sample smoothed echo/reverb volumes (exact at instant apply) */
    double echo_vol_s, reverb_vol_s;

    /* wow & flutter: rotating phasors, continuous phase accumulation.
     * osc[c][k] = (re, im) of the k-th oscillator for channel c; the
     * channel phases are offset so L and R wobble differently. */
    double wow_re[2][HE_WOW_OSC], wow_im[2][HE_WOW_OSC];
    double wow_cre[HE_WOW_OSC], wow_cim[HE_WOW_OSC];
    double wow_amp[HE_WOW_OSC];       /* fractional delay deviation at wow=1 */
    double wow_renorm;

    /* 3-spring reverb tank per channel: feedback delay + dispersive
     * allpass cascade in the loop, HP ~250 Hz + LP ~5 kHz loop filters */
    float spring[2][HE_REVERB_SPRINGS][HE_SPRING_RING];
    int spring_pos[2][HE_REVERB_SPRINGS];
    int spring_delay[2][HE_REVERB_SPRINGS];     /* samples at this fs */
    float apbuf[2][HE_REVERB_SPRINGS][HE_AP_STAGES][HE_AP_RING];
    int ap_pos[2][HE_REVERB_SPRINGS][HE_AP_STAGES];
    int ap_delay[2][HE_REVERB_SPRINGS][HE_AP_STAGES];
    double ap_g[HE_AP_STAGES];
    HeBqC spring_hp_c, spring_lp_c;
    HeBqS spring_hp_s[2][HE_REVERB_SPRINGS], spring_lp_s[2][HE_REVERB_SPRINGS];
    double spring_loop_g[HE_REVERB_SPRINGS];
    double spring_inj[2][HE_REVERB_SPRINGS];
    double spring_out_g[HE_REVERB_SPRINGS];
} HeState;

/* ---- lifecycle ---- */
int  he_init(HeState *s, int fs, int ch);         /* 0 ok, nonzero on bad fs/ch/OOM */
void he_apply(HeState *s, const HePreset *p);     /* instant apply (CLI/harness) */
/* Smooth live change; the first call after init applies instantly. */
void he_apply_rt(HeState *s, const HePreset *p);
void he_process(HeState *s, float *buf, int frames); /* interleaved stereo in place */

/* Mode selector: names, head levels (0/1 for heads 1..3) and reverb flag. */
const char *he_mode_name(int mode);              /* 1..12 -> "1 · head 1" ... "12 · reverb only" */
int  he_mode_heads(int mode, int heads[3]);      /* returns 1 if reverb active */
/* Head delay in ms at repeat_rate 0..1: head 1..3 -> 177..69, 337..131, 489..189 */
float he_head_ms(int head, float repeat_rate);
int  he_default_mode(void);                      /* 7 */

/* ---- presets ---- */
void he_preset_default(HePreset *p);
void he_preset_clamp(HePreset *p);
int  he_preset_parse_file(const char *path, HePreset *p, char *err, size_t errn);
int  he_preset_path(const char *name, char *buf, size_t n); /* presets/NAME.echo then ~/.config/huruecho/presets/NAME.echo */
int  he_preset_save_file(const char *path, const HePreset *p);
void he_preset_print(const HePreset *p, void (*out)(const char *line, void *ud), void *ud);

#ifdef __cplusplus
}
#endif
#endif
