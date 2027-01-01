/* shared_lifecycle_check.c - huruecho shared-file lifecycle (schema 1, no
 * legacy layout): default-path resolution, missing + create=0 refused and
 * not created, fresh create=1 defaults, params round-trip, short valid
 * new-schema file extended with its preset preserved (glue/huruverb
 * behaviour), short/corrupt files backed up & reset on create=1, and
 * create=0 on a corrupt file leaving it byte-for-byte untouched. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <glob.h>
#include <sys/stat.h>
#include "huruecho_shared.h"

#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } \
    else { printf("PASS "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int count_backups(const char *path)
{
    char pat[1200];
    snprintf(pat, sizeof(pat), "%s.bak.*", path);
    glob_t g;
    int n = (glob(pat, 0, NULL, &g) == 0) ? (int)g.gl_pathc : 0;
    if (g.gl_pathc) globfree(&g);
    return n;
}

static int write_new(const char *path, float rr, unsigned long long frames)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    HeShared sh;
    memset(&sh, 0, sizeof(sh));
    sh.magic = HE_SHARED_MAGIC;
    sh.schema = HE_SCHEMA;
    sh.fs = 48000;
    sh.seq = 9;
    he_preset_default(&sh.preset);
    sh.preset.repeat_rate = rr;
    sh.pseq = 4;
    sh.frames = frames;
    if (write(fd, &sh, sizeof(sh)) != (ssize_t)sizeof(sh)) { close(fd); return -1; }
    close(fd);
    return 0;
}

static int read_file_bytes(const char *path, unsigned char *buf, int cap, long *size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); return -1; }
    *size = (long)st.st_size;
    ssize_t n = read(fd, buf, (size_t)cap);
    close(fd);
    return n < 0 ? -1 : (int)n;
}

int main(void)
{
    int checks = 0, failures = 0;
    char dir[] = "/tmp/helifeXXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    char path[512], path2[512], path3[512], path4[512], path5[512], miss[512];
    snprintf(path, sizeof(path), "%s/shared", dir);
    snprintf(path2, sizeof(path2), "%s/short.shared", dir);
    snprintf(path3, sizeof(path3), "%s/shortbad.shared", dir);
    snprintf(path4, sizeof(path4), "%s/corrupt.shared", dir);
    snprintf(path5, sizeof(path5), "%s/badmagic.shared", dir);
    snprintf(miss, sizeof(miss), "%s/missing.shared", dir);

    /* default path: $HURUECHO_SHARED, else $XDG_RUNTIME_DIR/huruecho-<uid>.shared */
    {
        char buf[512], expect[512];
        setenv("HURUECHO_SHARED", path, 1);
        CHECK(he_shared_default_path(buf, sizeof(buf)) == 0 && !strcmp(buf, path),
              "default path honours HURUECHO_SHARED");
        unsetenv("HURUECHO_SHARED");
        setenv("XDG_RUNTIME_DIR", dir, 1);
        snprintf(expect, sizeof(expect), "%s/huruecho-%ld.shared", dir, (long)getuid());
        CHECK(he_shared_default_path(buf, sizeof(buf)) == 0 && !strcmp(buf, expect),
              "default path falls back to XDG_RUNTIME_DIR/huruecho-<uid>.shared");
        unsetenv("XDG_RUNTIME_DIR");
        CHECK(he_shared_default_path(buf, sizeof(buf)) == -1,
              "default path fails with neither env set");
    }

    /* 1. missing + create=0: refused, not created */
    CHECK(he_shared_open(miss, 0) == NULL, "create=0 on missing returns NULL");
    CHECK(access(miss, F_OK) != 0, "create=0 did not create the file");

    /* 2. fresh create=1: defaults, magic HEC1, schema 1; params round-trip */
    HeShared *sh = he_shared_open(path, 1);
    CHECK(sh != NULL, "fresh create=1 opens");
    if (sh) {
        HePreset def;
        he_preset_default(&def);
        CHECK(sh->magic == HE_SHARED_MAGIC && sh->magic == 0x48454331u,
              "fresh magic HEC1 (%x)", sh->magic);
        CHECK(sh->schema == HE_SCHEMA && sh->schema == 1u, "fresh schema 1 (%u)", sh->schema);
        CHECK(sh->preset.mode == def.mode && sh->preset.repeat_rate == def.repeat_rate &&
              sh->preset.intensity == def.intensity && sh->preset.echo_vol == def.echo_vol,
              "fresh preset is the huruecho default (mode %d)", sh->preset.mode);
        CHECK(he_shared_initialised(sh) == 0, "fresh file not initialised before first write");

        HePreset p;
        he_preset_default(&p);
        p.mode = 11;
        p.repeat_rate = 0.31f;
        p.intensity = 0.72f;
        p.bass = 0.65f;
        p.treble = 0.35f;
        p.echo_vol = 0.6f;
        p.reverb_vol = 0.15f;
        p.wow = 0.45f;
        p.drive = 0.45f;
        p.input_db = -2.0f;
        p.output_db = 1.5f;
        he_shared_write_params(sh, &p);
        CHECK(he_shared_initialised(sh) == 1, "initialised after write_params");
        HePreset got;
        int ok = he_shared_read_params(sh, &got);
        CHECK(ok == 1 && got.mode == 11 && got.repeat_rate == 0.31f &&
              got.intensity == 0.72f && got.bass == 0.65f && got.treble == 0.35f &&
              got.echo_vol == 0.6f && got.reverb_vol == 0.15f && got.wow == 0.45f &&
              got.drive == 0.45f && got.input_db == -2.0f && got.output_db == 1.5f,
              "params round-trip (mode %d rr %.2f echo %.2f)",
              got.mode, (double)got.repeat_rate, (double)got.echo_vol);
        he_shared_close(sh);

        sh = he_shared_open(path, 0);
        CHECK(sh != NULL, "reopen create=0 on a valid file opens");
        if (sh) {
            HePreset got2;
            CHECK(he_shared_read_params(sh, &got2) == 1 && got2.mode == 11 &&
                  got2.repeat_rate == 0.31f, "reopen preserves the written preset");
            he_shared_close(sh);
        }
    }

    /* 3. short new-schema (valid) file: extended to mapping size, preset
     * preserved, no backup (the glue/huruverb behaviour). */
    CHECK(write_new(path2, 0.81f, 777) == 0, "write short new-schema file");
    {
        HeShared *sh2 = he_shared_open(path2, 1);
        CHECK(sh2 != NULL, "open short valid file returned non-NULL");
        if (sh2) {
            CHECK(sh2->preset.repeat_rate == 0.81f, "short preset preserved (%.3f)",
                  (double)sh2->preset.repeat_rate);
            CHECK(sh2->frames == 777, "short frames preserved (%llu)", sh2->frames);
            struct stat st;
            CHECK(stat(path2, &st) == 0 && st.st_size == (off_t)HE_SHARED_SIZE,
                  "short file extended to mapping size (%ld)", (long)st.st_size);
            he_shared_close(sh2);
        }
        CHECK(count_backups(path2) == 0, "valid short file was not backed up");
    }

    /* 4. short corrupt file: backed up & reset to defaults on create=1 */
    {
        int fd = open(path3, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(fd >= 0, "create short corrupt file");
        if (fd >= 0) {
            const char *bad = "XXXXBAD!";
            if (write(fd, bad, 8) != 8) { }
            close(fd);
        }
        HeShared *sh3 = he_shared_open(path3, 1);
        CHECK(sh3 != NULL, "open short corrupt file returned non-NULL");
        if (sh3) {
            HePreset def;
            he_preset_default(&def);
            CHECK(sh3->magic == HE_SHARED_MAGIC && sh3->schema == HE_SCHEMA &&
                  sh3->preset.mode == def.mode &&
                  sh3->preset.repeat_rate == def.repeat_rate,
                  "short corrupt file reset to defaults");
            he_shared_close(sh3);
        }
        CHECK(count_backups(path3) == 1, "short corrupt file backed up (%d)",
              count_backups(path3));
    }

    /* 5. corrupt magic (full-size): backed up & reset on create=1 */
    {
        int fd = open(path5, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(fd >= 0, "create corrupt-magic file");
        if (fd >= 0) {
            HeShared bad;
            memset(&bad, 0, sizeof(bad));
            bad.magic = 0xDEADBEEFu;
            bad.schema = HE_SCHEMA;
            he_preset_default(&bad.preset);
            bad.preset.mode = 3;
            if (write(fd, &bad, sizeof(bad)) != (ssize_t)sizeof(bad)) { }
            close(fd);
        }
        HeShared *sh5 = he_shared_open(path5, 1);
        CHECK(sh5 != NULL, "open corrupt-magic file returned non-NULL");
        if (sh5) {
            HePreset def;
            he_preset_default(&def);
            CHECK(sh5->magic == HE_SHARED_MAGIC && sh5->schema == HE_SCHEMA &&
                  sh5->preset.mode == def.mode,
                  "corrupt magic reset to defaults (mode %d)", sh5->preset.mode);
            he_shared_close(sh5);
        }
        CHECK(count_backups(path5) == 1, "corrupt-magic file backed up (%d)",
              count_backups(path5));
    }

    /* 6. create=0 on a corrupt file: NULL, file byte-for-byte untouched */
    {
        int fd = open(path4, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(fd >= 0, "create corrupt file for create=0 test");
        if (fd >= 0) {
            const char *bad = "XXXXBAD!XXXXBAD!";
            if (write(fd, bad, 16) != 16) { }
            close(fd);
        }
        unsigned char before[64], after[64];
        long sz_before = 0, sz_after = 0;
        int nb_before = read_file_bytes(path4, before, sizeof(before), &sz_before);
        CHECK(nb_before == 16, "corrupt fixture readable (%d bytes)", nb_before);
        CHECK(he_shared_open(path4, 0) == NULL, "create=0 on corrupt returns NULL");
        int nb_after = read_file_bytes(path4, after, sizeof(after), &sz_after);
        CHECK(nb_after == 16 && sz_after == sz_before &&
              memcmp(before, after, 16) == 0,
              "create=0 left the corrupt file untouched (hash/size unchanged)");
        CHECK(count_backups(path4) == 0, "create=0 made no backup of the corrupt file");
        HeShared *sh4 = he_shared_open(path4, 1);
        CHECK(sh4 != NULL && sh4->schema == HE_SCHEMA,
              "create=1 recovers the corrupt file");
        CHECK(count_backups(path4) == 1, "create=1 backed up the corrupt file");
        if (sh4) he_shared_close(sh4);
    }

    {
        char rm[600];
        snprintf(rm, sizeof(rm), "rm -rf '%s'", dir);
        if (system(rm) != 0) { /* best effort */ }
    }

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
