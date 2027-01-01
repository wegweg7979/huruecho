/* huruecho_presets.c - preset defaults, .echo text parser/printer, names. */
#include "huruecho_dsp.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float clampf(float x, float lo, float hi)
{
    if (!(x == x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}

/* ---- RE-201 mode selector (heads 1..3 / reverb) ------------------------- */
static const int kModeHeads[HE_MODES][HE_HEADS] = {
    { 1, 0, 0 }, /*  1: head 1 */
    { 0, 1, 0 }, /*  2: head 2 */
    { 0, 0, 1 }, /*  3: head 3 */
    { 0, 1, 1 }, /*  4: heads 2+3 */
    { 1, 0, 0 }, /*  5: head 1 + reverb */
    { 0, 1, 0 }, /*  6: head 2 + reverb */
    { 0, 0, 1 }, /*  7: head 3 + reverb */
    { 1, 1, 0 }, /*  8: heads 1+2 + reverb */
    { 0, 1, 1 }, /*  9: heads 2+3 + reverb */
    { 1, 0, 1 }, /* 10: heads 1+3 + reverb */
    { 1, 1, 1 }, /* 11: heads 1+2+3 + reverb */
    { 0, 0, 0 }, /* 12: reverb only */
};
static const int kModeReverb[HE_MODES] = {
    0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1
};

const char *he_mode_name(int mode)
{
    switch (mode) {
    case 1:  return "1 · head 1";
    case 2:  return "2 · head 2";
    case 3:  return "3 · head 3";
    case 4:  return "4 · heads 2+3";
    case 5:  return "5 · head 1 + reverb";
    case 6:  return "6 · head 2 + reverb";
    case 7:  return "7 · head 3 + reverb";
    case 8:  return "8 · heads 1+2 + reverb";
    case 9:  return "9 · heads 2+3 + reverb";
    case 10: return "10 · heads 1+3 + reverb";
    case 11: return "11 · heads 1+2+3 + reverb";
    case 12: return "12 · reverb only";
    default: return "7 · head 3 + reverb";
    }
}

int he_mode_heads(int mode, int heads[3])
{
    if (heads) {
        if (mode < 1 || mode > HE_MODES) {
            heads[0] = heads[1] = heads[2] = 0;
        } else {
            for (int h = 0; h < HE_HEADS; ++h) heads[h] = kModeHeads[mode - 1][h];
        }
    }
    if (mode < 1 || mode > HE_MODES) return 0;
    return kModeReverb[mode - 1];
}

float he_head_ms(int head, float repeat_rate)
{
    float rr = clampf(repeat_rate, 0.0f, 1.0f);
    switch (head) {
    case 1:  return 177.0f - 108.0f * rr;
    case 2:  return 337.0f - 206.0f * rr;
    case 3:  return 489.0f - 300.0f * rr;
    default: return 177.0f - 108.0f * rr;
    }
}

int he_default_mode(void)
{
    return 7;
}

void he_preset_default(HePreset *p)
{
    memset(p, 0, sizeof(*p));
    p->mode = he_default_mode();
    p->repeat_rate = 0.500f;
    p->intensity = 0.350f;
    p->bass = 0.500f;
    p->treble = 0.500f;
    p->echo_vol = 0.500f;
    p->reverb_vol = 0.300f;
    p->wow = 0.350f;
    p->drive = 0.350f;
    p->input_db = 0.0f;
    p->output_db = 0.0f;
}

void he_preset_clamp(HePreset *p)
{
    if (p->mode < 1 || p->mode > HE_MODES) p->mode = he_default_mode();
    p->repeat_rate = clampf(p->repeat_rate, 0.0f, 1.0f);
    p->intensity = clampf(p->intensity, 0.0f, 1.0f);
    p->bass = clampf(p->bass, 0.0f, 1.0f);
    p->treble = clampf(p->treble, 0.0f, 1.0f);
    p->echo_vol = clampf(p->echo_vol, 0.0f, 1.0f);
    p->reverb_vol = clampf(p->reverb_vol, 0.0f, 1.0f);
    p->wow = clampf(p->wow, 0.0f, 1.0f);
    p->drive = clampf(p->drive, 0.0f, 1.0f);
    p->input_db = clampf(p->input_db, -24.0f, 24.0f);
    p->output_db = clampf(p->output_db, -24.0f, 24.0f);
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

/* Parse a whole value as a float; trailing junk is an error, like the mode. */
static int parse_float(const char *path, int lineno, const char *key,
                       const char *val, float *out, char *err, size_t errn)
{
    if (!*val) goto bad;
    {
        char *end = NULL;
        double v = strtod(val, &end);
        if (end == val || *end) goto bad;
        *out = (float)v;
        return 0;
    }
bad:
    if (err) snprintf(err, errn, "%s:%d: bad %s value '%s'", path, lineno, key, val);
    return -1;
}

static int parse_mode(const char *path, int lineno, const char *val,
                      int *out, char *err, size_t errn)
{
    if (!*val) goto bad;
    {
        char *end = NULL;
        long v = strtol(val, &end, 10);
        if (end == val || *end || v < 1 || v > HE_MODES) goto bad;
        *out = (int)v;
        return 0;
    }
bad:
    if (err) snprintf(err, errn, "%s:%d: bad mode value '%s' (1..12)", path, lineno, val);
    return -1;
}

int he_preset_parse_file(const char *path, HePreset *p, char *err, size_t errn)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        if (err) snprintf(err, errn, "cannot open %s", path);
        return -1;
    }
    he_preset_default(p);
    char line[512];
    int lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *s = trim(line);
        if (!*s) continue;
        char *eq = strchr(s, '=');
        if (!eq) {
            if (err) snprintf(err, errn, "%s:%d: expected key = value", path, lineno);
            fclose(f);
            return -1;
        }
        *eq = 0;
        char *key = trim(s);
        char *val = trim(eq + 1);
        float fv = 0.0f;
        int bad = 0;
        if (!strcmp(key, "mode")) {
            bad = parse_mode(path, lineno, val, &p->mode, err, errn) != 0;
        } else if (!strcmp(key, "repeat_rate")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->repeat_rate = fv;
        } else if (!strcmp(key, "intensity")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->intensity = fv;
        } else if (!strcmp(key, "bass")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->bass = fv;
        } else if (!strcmp(key, "treble")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->treble = fv;
        } else if (!strcmp(key, "echo_vol")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->echo_vol = fv;
        } else if (!strcmp(key, "reverb_vol")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->reverb_vol = fv;
        } else if (!strcmp(key, "wow")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->wow = fv;
        } else if (!strcmp(key, "drive")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->drive = fv;
        } else if (!strcmp(key, "input") || !strcmp(key, "input_db")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->input_db = fv;
        } else if (!strcmp(key, "output") || !strcmp(key, "output_db")) {
            bad = parse_float(path, lineno, key, val, &fv, err, errn) != 0; p->output_db = fv;
        } else {
            if (err) snprintf(err, errn, "%s:%d: unknown key '%s'", path, lineno, key);
            fclose(f);
            return -1;
        }
        if (bad) {
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    he_preset_clamp(p);
    return 0;
}

int he_preset_path(const char *name, char *buf, size_t n)
{
    if (!name || !*name || !buf || !n) return -1;
    if (strchr(name, '/')) {
        snprintf(buf, n, "%s", name);
        return 0;
    }
    snprintf(buf, n, "presets/%s.echo", name);
    FILE *f = fopen(buf, "r");
    if (f) { fclose(f); return 0; }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg)
        snprintf(buf, n, "%s/huruecho/presets/%s.echo", xdg, name);
    else
        snprintf(buf, n, "%s/.config/huruecho/presets/%s.echo",
                 getenv("HOME") ? getenv("HOME") : ".", name);
    f = fopen(buf, "r");
    if (f) { fclose(f); return 0; }
    return -1;
}

void he_preset_print(const HePreset *p, void (*out)(const char *line, void *ud), void *ud)
{
    char line[512];
#define LINE(fmt, ...) do { snprintf(line, sizeof(line), fmt, __VA_ARGS__); out(line, ud); } while (0)
    LINE("mode = %d", p->mode);
    LINE("repeat_rate = %.3f", (double)p->repeat_rate);
    LINE("intensity = %.3f", (double)p->intensity);
    LINE("bass = %.3f", (double)p->bass);
    LINE("treble = %.3f", (double)p->treble);
    LINE("echo_vol = %.3f", (double)p->echo_vol);
    LINE("reverb_vol = %.3f", (double)p->reverb_vol);
    LINE("wow = %.3f", (double)p->wow);
    LINE("drive = %.3f", (double)p->drive);
    LINE("input = %.1f", (double)p->input_db);
    LINE("output = %.1f", (double)p->output_db);
#undef LINE
}

static void save_line(const char *line, void *ud)
{
    fprintf((FILE *)ud, "%s\n", line);
}

int he_preset_save_file(const char *path, const HePreset *p)
{
    if (!path || !p) return -1;
    HePreset tmp = *p;
    he_preset_clamp(&tmp);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    he_preset_print(&tmp, save_line, f);
    return fclose(f) == 0 ? 0 : -1;
}
