/* huruecho_ladspa.c - LADSPA wrapper around the huruecho DSP core.
 *
 * One class:
 *   huruecho_tape_echo (unique id 26001) 2 in / 2 out / 1 control (Bypass)
 *
 * The preset does NOT ride control ports: LADSPA controls are static at
 * instance time and the chain config is only read at daemon start. It
 * lives in the mmap'd file shared with the window
 * ($XDG_RUNTIME_DIR/huruecho-<uid>.shared, or $HURUECHO_SHARED), which
 * this plugin reads every run() block. The plugin publishes the analysed
 * input/output spectrum and levels into the same file, so the window's
 * analyser shows the audio the chain actually processed.
 */
#include "ladspa_min.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "huruecho_dsp.h"
#include "huruecho_shared.h"
#include "glue_ladspa.h"

#define HE_PLUGIN_CHUNK 512
#define HE_UNIQUE_ID 26001u

typedef struct {
    HeState dsp;
    HeSpec spec_in, spec_out;
    HeShared *shared;
    HePreset preset_buf;
    char *shared_path;
    unsigned long fs;
    int ch;
    int ready;
    int bypassed;            /* bypass port state, published to the GUI */
    unsigned last_seq;
    unsigned long long frames;
    LADSPA_Data *port[8];
    float *in_buf;      /* HE_PLUGIN_CHUNK * 2 interleaved scratch */
    float *mono_in;
    float *mono_out;
    double in_sq, out_sq;
    int meter_frames;
    float in_bins[HE_BINS], out_bins[HE_BINS];
    int bins_valid;
    float in_level_db, out_level_db;
    int has_level;
} Plugin;

static char *shared_path_new(void)
{
    char buf[512];
    if (he_shared_default_path(buf, sizeof(buf)) != 0) return NULL;
    return strdup(buf);
}

static void attach_shared(Plugin *p)
{
    if (!p->shared_path || p->shared) return;
    p->shared = he_shared_open(p->shared_path, 1);
    if (p->shared) p->shared->fs = (int)p->fs;
}

/* Seed the DSP from defaults overridden by the shared file (when it has
 * been written), apply instantly and baseline last_seq to the current
 * seq so the first run() blocks use exactly this preset: bit-identical
 * to the CLI --raw render of the same preset. */
static void seed_preset(Plugin *p)
{
    he_preset_default(&p->preset_buf);
    if (p->shared && he_shared_initialised(p->shared))
        he_shared_read_params(p->shared, &p->preset_buf);
    he_preset_clamp(&p->preset_buf);
    he_apply(&p->dsp, &p->preset_buf);
    p->last_seq = p->shared ? __atomic_load_n(&p->shared->seq, __ATOMIC_ACQUIRE) : 0;
    if (p->shared) p->shared->fs = (int)p->fs;
}

static void ensure_shared(Plugin *p)
{
    if (p->shared || !p->shared_path) return;
    attach_shared(p);
}

static void publish(Plugin *p)
{
    HeShared *sh = p->shared;
    if (!sh) return;
    unsigned s = __atomic_load_n(&sh->pseq, __ATOMIC_RELAXED);
    __atomic_store_n(&sh->pseq, s + 1, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    sh->fs = (int)p->fs;
    sh->running = 1;
    sh->bypassed = p->bypassed;
    sh->frames = p->frames;
    if (p->bins_valid) {
        memcpy((void *)sh->in_bins_db, p->in_bins, sizeof(p->in_bins));
        memcpy((void *)sh->out_bins_db, p->out_bins, sizeof(p->out_bins));
        p->bins_valid = 0;
    }
    if (p->has_level) {
        sh->in_level_db = p->in_level_db;
        sh->out_level_db = p->out_level_db;
        p->has_level = 0;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_store_n(&sh->pseq, s + 2, __ATOMIC_RELEASE);
}

static LADSPA_Handle hs_instantiate(const LADSPA_Descriptor *d, unsigned long SampleRate)
{
    (void)d;
    Plugin *p = (Plugin *)calloc(1, sizeof(Plugin));
    if (!p) return NULL;
    p->fs = SampleRate ? SampleRate : 48000;
    p->ch = 2;
    if (he_init(&p->dsp, (int)p->fs, 2) != 0) { free(p); return NULL; }
    he_spec_init(&p->spec_in, (int)p->fs);
    he_spec_init(&p->spec_out, (int)p->fs);
    for (int b = 0; b < HE_BINS; ++b) {
        p->in_bins[b] = -120.0f;
        p->out_bins[b] = -120.0f;
    }
    p->in_buf = (float *)calloc(HE_PLUGIN_CHUNK * 2, sizeof(float));
    p->mono_in = (float *)calloc(HE_PLUGIN_CHUNK, sizeof(float));
    p->mono_out = (float *)calloc(HE_PLUGIN_CHUNK, sizeof(float));
    if (!p->in_buf || !p->mono_in || !p->mono_out) {
        free(p->in_buf); free(p->mono_in); free(p->mono_out); free(p);
        return NULL;
    }
    p->shared_path = shared_path_new();
    attach_shared(p);
    seed_preset(p);
    return p;
}

static void hs_connect_port(LADSPA_Handle inst, unsigned long port, LADSPA_Data *data)
{
    Plugin *p = (Plugin *)inst;
    if (p && port < 8) p->port[port] = data;
}

static void hs_activate(LADSPA_Handle inst)
{
    Plugin *p = (Plugin *)inst;
    if (!p) return;
    /* PipeWire re-calls activate on suspend/resume (and a host may between
     * blocks mid-edit): keep the mapping, last_seq and live DSP state --
     * only attach (and seed) if instantiate could not. */
    if (!p->shared) {
        attach_shared(p);
        if (p->shared) seed_preset(p);
    }
    p->ready = 1;
}

static void he_process_adapter(void *dsp, float *buf, int n)
{
    he_process((HeState *)dsp, buf, n);
}

static void he_apply_rt_adapter(void *dsp, const void *preset)
{
    he_apply_rt((HeState *)dsp, (const HePreset *)preset);
}

static void he_publish_adapter(void *ctx)
{
    publish((Plugin *)ctx);
}

static void hs_run(LADSPA_Handle inst, unsigned long SampleCount)
{
    Plugin *p = (Plugin *)inst;
    if (!p || !SampleCount) return;
    LADSPA_Data *inL = p->port[0], *inR = p->port[1];
    LADSPA_Data *outL = p->port[2], *outR = p->port[3];
    if (!inL || !inR || !outL || !outR) return;
    ensure_shared(p);

    GlueShared g;
    glue_shared_desc(&g, p->shared, HE_SHARED_SIZE, HE_SHARED_MAGIC, HE_SCHEMA,
        offsetof(HeShared, preset), sizeof(HePreset),
        offsetof(HeShared, magic), offsetof(HeShared, schema),
        offsetof(HeShared, seq), offsetof(HeShared, pseq));

    GlueLadspa gl = {
        .dsp = &p->dsp,
        .spec_in = &p->spec_in, .spec_out = &p->spec_out,
        .shared = p->shared ? &g : NULL,
        .in_buf = p->in_buf, .mono_in = p->mono_in, .mono_out = p->mono_out,
        .in_bins = p->in_bins, .out_bins = p->out_bins,
        .preset_buf = &p->preset_buf, .preset_size = sizeof(HePreset),
        .last_seq = &p->last_seq, .frames = &p->frames,
        .bins_valid = &p->bins_valid, .has_level = &p->has_level,
        .in_sq = &p->in_sq, .out_sq = &p->out_sq, .meter_frames = &p->meter_frames,
        .in_level_db = &p->in_level_db, .out_level_db = &p->out_level_db,
        .bypassed = &p->bypassed, .bypass_port = (float *)p->port[4],
        .chunk = HE_PLUGIN_CHUNK,
        .process = he_process_adapter,
        .apply_rt = he_apply_rt_adapter,
        .publish = he_publish_adapter,
        .publish_ctx = p,
    };
    glue_ladspa_run(&gl, (float *)inL, (float *)inR, (float *)outL, (float *)outR,
        SampleCount);
}

static void hs_deactivate(LADSPA_Handle inst)
{
    Plugin *p = (Plugin *)inst;
    if (p && p->shared) {
        unsigned s = __atomic_load_n(&p->shared->pseq, __ATOMIC_RELAXED);
        __atomic_store_n(&p->shared->pseq, s + 1, __ATOMIC_RELEASE);
        p->shared->running = 0;
        __atomic_store_n(&p->shared->pseq, s + 2, __ATOMIC_RELEASE);
    }
}

static void hs_cleanup(LADSPA_Handle inst)
{
    Plugin *p = (Plugin *)inst;
    if (!p) return;
    if (p->shared) he_shared_close(p->shared);
    free(p->shared_path);
    free(p->in_buf);
    free(p->mono_in);
    free(p->mono_out);
    free(p);
}

/* ---- descriptor tables (audio ports first, control after) ---- */
static const LADSPA_PortDescriptor kPortDesc[5] = {
    LADSPA_PORT_INPUT | LADSPA_PORT_AUDIO,
    LADSPA_PORT_INPUT | LADSPA_PORT_AUDIO,
    LADSPA_PORT_OUTPUT | LADSPA_PORT_AUDIO,
    LADSPA_PORT_OUTPUT | LADSPA_PORT_AUDIO,
    LADSPA_PORT_INPUT | LADSPA_PORT_CONTROL,
};

static const char *const kPortNames[5] = {
    "Input L", "Input R", "Output L", "Output R", "Bypass"
};

static const LADSPA_PortRangeHint kPortHints[5] = {
    { 0, 0.0f, 0.0f },
    { 0, 0.0f, 0.0f },
    { 0, 0.0f, 0.0f },
    { 0, 0.0f, 0.0f },
    { LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE |
      LADSPA_HINT_INTEGER | LADSPA_HINT_DEFAULT_0, 0.0f, 1.0f },
};

static const LADSPA_Descriptor kDesc = {
    HE_UNIQUE_ID,
    "huruecho_tape_echo",
    LADSPA_PROPERTY_HARD_RT_CAPABLE,
    "huruecho Space Echo",
    "Huru",
    "MIT",
    5,
    kPortDesc,
    (const char **)kPortNames,
    kPortHints,
    NULL,
    hs_instantiate,
    hs_connect_port,
    hs_activate,
    hs_run,
    NULL,
    NULL,
    hs_deactivate,
    hs_cleanup,
};

const LADSPA_Descriptor *ladspa_descriptor(unsigned long index)
{
    return index == 0 ? &kDesc : NULL;
}
