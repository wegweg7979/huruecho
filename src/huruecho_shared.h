/* huruecho_shared.h - the one definition of the GUI <-> engine state.
 *
 * Both sides include this header and map the same file in $XDG_RUNTIME_DIR:
 *   - the GUI writes the full preset under a seqlock (`seq`);
 *   - the engine reads it per block and publishes back the input/output
 *     spectrum and levels under `pseq`.
 */
#ifndef HURUECHO_SHARED_H
#define HURUECHO_SHARED_H

#include <stddef.h>
#include <stdint.h>

#include "glue_spectrum.h"
#include "huruecho_dsp.h"

#define HE_BINS         GLUE_BINS   /* 96 */
#define HE_FFT_N        GLUE_FFT_N  /* 4096 */
#define HE_SHARED_MAGIC 0x48454331u /* "HEC1" */
#define HE_SCHEMA       1u
#define HE_SHARED_SIZE  (1u * 1024u * 1024u)

typedef struct {
    unsigned int magic;
    int fs;
    uint32_t schema;
    volatile unsigned int seq;
    HePreset preset;
    volatile unsigned int pseq;
    int running;
    int bypassed;
    unsigned long long frames;
    float in_level_db, out_level_db;
    float in_bins_db[HE_BINS];
    float out_bins_db[HE_BINS];
} HeShared;

#ifdef __cplusplus
extern "C" {
#endif

int he_shared_default_path(char *buf, size_t n); /* $HURUECHO_SHARED, else $XDG_RUNTIME_DIR/huruecho-<uid>.shared */
HeShared *he_shared_open(const char *path, int create);
void he_shared_close(HeShared *sh);
int he_shared_initialised(const HeShared *sh);
int he_shared_read_params(const HeShared *sh, HePreset *out);
void he_shared_write_params(HeShared *sh, const HePreset *p);

/* Print/save a preset in the .echo text format. */
int he_preset_save_file(const char *path, const HePreset *p);

/* Log-spaced spectrum engine (shared by the GUI analyser; no alloc at run). */
typedef GlueSpec HeSpec;

static inline void he_spec_init(HeSpec *sp, int fs) { glue_spec_init(sp, fs, GLUE_FFT_N, GLUE_BINS); }
static inline void he_spec_reset(HeSpec *sp) { glue_spec_reset(sp); }
static inline int he_spec_push(HeSpec *sp, const float *mono, int frames,
                              float *bins_db)
{ return glue_spec_push(sp, mono, frames, bins_db); }
static inline double he_bin_freq(int b) { return glue_bin_freq(b); }

#ifdef __cplusplus
}
#endif
#endif
