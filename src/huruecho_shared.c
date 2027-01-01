/* huruecho_shared.c - mmap state file with seqlock handoff (params out,
 * spectrum back). The file lock/mapping/seqlock lives in glue_shared.c;
 * this keeps the huruecho schema (no legacy layout: legacy_magic=0,
 * legacy_size=0, migrate=NULL) and thin wrappers. The spectrum engine is
 * glue_spectrum.c. */
#include "huruecho_shared.h"
#include "glue_shared.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void he_shared_reset(HeShared *sh)
{
    memset(sh, 0, sizeof(*sh));
    sh->magic = HE_SHARED_MAGIC;
    sh->schema = HE_SCHEMA;
    sh->seq = 0;
    sh->pseq = 0;
    sh->running = 0;
    sh->bypassed = 0;
    he_preset_default(&sh->preset);
    he_preset_clamp(&sh->preset);
}

static void he_glue_reset(GlueShared *g, void *user)
{
    (void)user;
    he_shared_reset((HeShared *)g->base);
}

static GlueShared he_desc(const HeShared *sh)
{
    GlueShared g;
    glue_shared_desc(&g, (void *)sh, HE_SHARED_SIZE,
        HE_SHARED_MAGIC, HE_SCHEMA,
        offsetof(HeShared, preset), sizeof(HePreset),
        offsetof(HeShared, magic), offsetof(HeShared, schema),
        offsetof(HeShared, seq), offsetof(HeShared, pseq));
    return g;
}

int he_shared_default_path(char *buf, size_t n)
{
    const char *explicit_path = getenv("HURUECHO_SHARED");
    if (explicit_path && *explicit_path)
        return snprintf(buf, n, "%s", explicit_path) < (int)n ? 0 : -1;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) return -1;
    return snprintf(buf, n, "%s/huruecho-%ld.shared", runtime, (long)getuid()) < (int)n ? 0 : -1;
}

HeShared *he_shared_open(const char *path, int create)
{
    if (!path || !*path) return NULL;
    GlueShared g;
    return glue_shared_open(&g, path, create,
        HE_SHARED_MAGIC, HE_SCHEMA, HE_SHARED_SIZE,
        offsetof(HeShared, preset), sizeof(HePreset),
        offsetof(HeShared, magic), offsetof(HeShared, schema),
        offsetof(HeShared, seq), offsetof(HeShared, pseq),
        0, 0,
        he_glue_reset, NULL, NULL, NULL);
}

void he_shared_close(HeShared *sh)
{
    if (sh) { GlueShared g = he_desc(sh); glue_shared_close(&g); }
}

int he_shared_initialised(const HeShared *sh)
{
    if (!sh) return 0;
    GlueShared g = he_desc(sh);
    return glue_shared_initialised(&g);
}

int he_shared_read_params(const HeShared *sh, HePreset *out)
{
    if (!sh || !out) return 0;
    GlueShared g = he_desc(sh);
    return glue_shared_read_params(&g, out);
}

void he_shared_write_params(HeShared *sh, const HePreset *p)
{
    if (!sh || !p) return;
    HePreset tmp = *p;
    he_preset_clamp(&tmp);
    GlueShared g = he_desc(sh);
    glue_shared_write_params(&g, &tmp);
}
