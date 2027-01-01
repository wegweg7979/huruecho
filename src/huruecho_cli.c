/* huruecho_cli.c - offline renderer for the huruecho tape echo.
 *
 *   huruecho [options] IN OUT         render a file through ffmpeg
 *   huruecho --raw [options]          f32le stereo stdin -> stdout
 *   huruecho --emit-conf [--plugin PATH] [--target NAME] [--input NAME|system]
 *                       PipeWire filter-chain block ("system" presents the
 *                       sink; a '<sink>.monitor' name becomes the native tap)
 *   huruecho --print-config [opts]    show the effective preset
 *   huruecho --list-presets
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "huruecho_dsp.h"

static void usage(FILE *out)
{
    fprintf(out,
        "Usage: huruecho [options] IN OUT | --raw [options] | --print-config [options]\n"
        "  --preset NAME       preset (./presets/NAME.echo or ~/.config/huruecho/presets)\n"
        "  --config FILE       preset file path\n"
        "  --mode 1..12        RE-201 mode selector position (strict integer)\n"
        "  --repeat-rate 0..1  tape speed: 0 slow/long, 1 fast/short\n"
        "  --intensity 0..1    feedback (self-oscillates above ~0.89)\n"
        "  --bass 0..1         echo low shelf @ 250 Hz (0.5 neutral, +/-12 dB)\n"
        "  --treble 0..1       echo high shelf @ 3 kHz (0.5 neutral, +/-12 dB)\n"
        "  --echo 0..1         echo volume\n"
        "  --reverb 0..1       spring reverb volume\n"
        "  --wow 0..1          wow & flutter depth\n"
        "  --drive 0..1        tape record saturation\n"
        "  --in DB             input level (-24..24)\n"
        "  --out DB            output level (-24..24)\n"
        "  --rate HZ           sample rate for --raw / decode (default 48000)\n"
        "  --raw               raw f32le stereo on stdin -> stdout\n"
        "  --emit-conf         print the PipeWire filter-chain config block\n"
        "  --plugin PATH       plugin path to write into the emitted config\n"
        "  --target NAME       hardware sink to attach the chain playback to\n"
        "  --print-config      print the effective preset and exit\n"
        "  --list-presets      list preset names\n");
}

static void list_presets(void)
{
    const char *xdg = getenv("XDG_CONFIG_HOME");
    char dir[512];
    if (xdg && *xdg) snprintf(dir, sizeof(dir), "%s/huruecho/presets", xdg);
    else snprintf(dir, sizeof(dir), "%s/.config/huruecho/presets",
                  getenv("HOME") ? getenv("HOME") : ".");
    char cmd[700];
    snprintf(cmd, sizeof(cmd),
             "for d in presets '%s'; do ls -1 \"$d\" 2>/dev/null; done | "
             "sed -n 's/\\.echo$//p' | sort -u", dir);
    if (system(cmd) != 0) { /* ls noise is fine */ }
}

static void print_line(const char *line, void *ud)
{
    (void)ud;
    puts(line);
}


/* Requested node latency in frames: $HURUECHO_LATENCY, default 256 (~5.3 ms
 * at 48 kHz instead of PipeWire's 1024-frame default quantum); 0 disables
 * the request (no node.latency emitted). */
static int latency_frames(const char *envname)
{
    const char *e = getenv(envname);
    if (e && *e) {
        char *end = NULL;
        long v = strtol(e, &end, 10);
        if (end && !*end) {
            if (v == 0) return 0;
            if (v >= 32 && v <= 8192) return (int)v;
        }
    }
    return 256;
}

/* Escaped SPA string body, at most n bytes of s: a monitor tap prints the
 * sink name with the ".monitor" suffix dropped and must stay escaped. */
static void fprint_conf_body(const char *s, size_t n)
{
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); n-- > 0 && *p; ++p) {
        if (*p == '"' || *p == '\\') { putchar('\\'); putchar(*p); }
        else if (*p < 0x20 || *p == 0x7f) putchar(' ');
        else putchar(*p);
    }
}

static void print_conf_string(const char *s)
{
    putchar('"');
    fprint_conf_body(s, s ? strlen(s) : 0);
    putchar('"');
}

static void print_conf_string_n(const char *s, size_t n)
{
    putchar('"');
    fprint_conf_body(s, n);
    putchar('"');
}

/* A Pulse sink-monitor source name ("<sink>.monitor"). Such a node exists
 * only inside pipewire-pulse: the native graph has the sink's monitor port
 * to link to instead. */
static int ends_with_monitor(const char *s)
{
    size_t n = s ? strlen(s) : 0;
    return n > 8 && strcmp(s + n - 8, ".monitor") == 0;
}

static void emit_conf(const char *plugin, const char *target, const char *input)
{
    const char *pl = (plugin && *plugin) ? plugin : "";
    const int lat = latency_frames("HURUECHO_LATENCY");
    const int source_mode = input && *input && strcmp(input, "system") != 0;
    /* A sink monitor is a Pulse-layer name: nothing to point at in a graph
     * without pipewire-pulse. WirePlumber links a capture stream to a sink's
     * monitor ports only when the stream asks for the sink itself
     * (stream.capture.sink), so the suffix comes off and the flag goes on —
     * the same config then works with or without the Pulse layer. */
    const int monitor_tap = source_mode && ends_with_monitor(input);
    printf("# huruecho - PipeWire filter chain\n");
    if (lat > 0) printf("# node latency request: %d/48000 frames (~%.1f ms; $HURUECHO_LATENCY)\n", lat, lat * 1000.0 / 48000);
    if (source_mode) {
        printf("# input: source "); print_conf_string(input);
        printf(monitor_tap ? " (native sink monitor tap; no virtual sink)\n"
                           : " (capture target; no virtual sink)\n");
    }
    printf("# generated by huruecho --emit-conf\n\n");
    printf("context.modules = [\n");
    printf("    {   name = libpipewire-module-filter-chain\n");
    printf("        flags = [ nofail ]\n");
    printf("        args = {\n");
    printf("            node.description = \"huruecho tape echo\"\n");
    printf("            media.name       = \"huruecho Space Echo-style tape echo\"\n");
    printf("            filter.graph = {\n");
    printf("                nodes = [\n");
    printf("                    {\n");
    printf("                        type   = ladspa\n");
    printf("                        name   = echo\n");
    printf("                        plugin = \"%s\"\n", pl);
    printf("                        label  = huruecho_tape_echo\n");
    printf("                        control = {\n");
    printf("                            0 = 0\n"); /* Bypass = off */
    printf("                        }\n");
    printf("                    }\n");
    printf("                ]\n");
    printf("                inputs  = [ \"echo:Input L\" \"echo:Input R\" ]\n");
    printf("                outputs = [ \"echo:Output L\" \"echo:Output R\" ]\n");
    printf("            }\n");
    printf("            capture.props = {\n");
    if (source_mode) {
        printf("                node.name        = \"huruecho.capture\"\n");
        printf("                node.description = \"huruecho tape echo\"\n");
        printf("                audio.channels   = 2\n");
        printf("                audio.position   = [ FL FR ]\n");
        if (lat > 0) printf("                node.latency     = \"%d/48000\"\n", lat);
        printf("                node.passive     = true\n");
        if (monitor_tap) printf("                stream.capture.sink = true\n");
        printf("                target.object    = ");
        /* A monitor tap targets the sink itself: its monitor ports are what
         * WirePlumber connects when stream.capture.sink is set. */
        if (monitor_tap) print_conf_string_n(input, strlen(input) - 8);
        else print_conf_string(input);
        printf("\n");
    } else {
        printf("                node.name        = \"huruecho.sink\"\n");
        printf("                node.description = \"huruecho tape echo\"\n");
        printf("                media.class      = \"Audio/Sink\"\n");
        printf("                audio.channels   = 2\n");
        printf("                audio.position   = [ FL FR ]\n");
        if (lat > 0) printf("                node.latency     = \"%d/48000\"\n", lat);
        printf("                node.passive     = true\n");
    }
    printf("            }\n");
    printf("            playback.props = {\n");
    printf("                node.name    = \"huruecho.playback\"\n");
    if (lat > 0) printf("                node.latency = \"%d/48000\"\n", lat);
    printf("                node.passive = true\n");
    if (target && *target) printf("                node.target  = \"%s\"\n", target);
    printf("            }\n");
    printf("        }\n");
    printf("    }\n");
    printf("]\n");
}

static int process_raw(HeState *st, FILE *in, FILE *out, int ch)
{
    float buf[512 * 2];
    for (;;) {
        size_t got = fread(buf, sizeof(float), 512 * (size_t)ch, in);
        if (got == 0) break;
        int frames = (int)(got / (size_t)ch);
        if (frames <= 0) break;
        he_process(st, buf, frames);
        if (fwrite(buf, sizeof(float), (size_t)frames * (size_t)ch, out) !=
            (size_t)frames * (size_t)ch)
            return -1;
    }
    return 0;
}

/* Strict integer for --mode: reject empty, nonnumeric, trailing junk and
 * out-of-set values at the argv boundary (exit 2), like hurusat's discrete
 * options. Preset files keep the tolerant clamp in he_preset_clamp. */
static int parse_mode_arg(const char *s, int *out)
{
    if (!s || !*s) return -1;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || !end || *end || v < 1 || v > HE_MODES) return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char *argv[])
{
    const char *preset = NULL, *cfg = NULL;
    int raw = 0, show = 0, list = 0, fs = 48000, emit = 0;
    const char *plugin = NULL, *target = NULL, *input = NULL;
    const char *pos[4] = {0};
    int npos = 0;

    HePreset p;
    he_preset_default(&p);

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--preset") && i + 1 < argc) preset = argv[++i];
        else if (!strcmp(argv[i], "--config") && i + 1 < argc) cfg = argv[++i];
    }
    if (preset || cfg) {
        char path[600];
        if (!cfg) {
            if (he_preset_path(preset, path, sizeof(path)) != 0) {
                fprintf(stderr, "huruecho: preset '%s' not found\n", preset);
                return 1;
            }
            cfg = path;
        }
        char err[256] = "";
        if (he_preset_parse_file(cfg, &p, err, sizeof(err)) != 0) {
            fprintf(stderr, "huruecho: %s\n", err);
            return 1;
        }
    }

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--preset") || !strcmp(argv[i], "--config")) { i++; continue; }
        if (!strcmp(argv[i], "--mode") && i + 1 < argc) {
            int m;
            if (parse_mode_arg(argv[++i], &m) != 0) {
                fprintf(stderr, "huruecho: bad --mode '%s' (expected integer 1..12)\n", argv[i]);
                return 2;
            }
            p.mode = m;
        } else if (!strcmp(argv[i], "--repeat-rate") && i + 1 < argc) p.repeat_rate = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--intensity") && i + 1 < argc) p.intensity = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--bass") && i + 1 < argc) p.bass = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--treble") && i + 1 < argc) p.treble = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--echo") && i + 1 < argc) p.echo_vol = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--reverb") && i + 1 < argc) p.reverb_vol = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--wow") && i + 1 < argc) p.wow = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--drive") && i + 1 < argc) p.drive = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--in") && i + 1 < argc) p.input_db = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) p.output_db = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--rate") && i + 1 < argc) {
            fs = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--raw")) raw = 1;
        else if (!strcmp(argv[i], "--emit-conf")) emit = 1;
        else if (!strcmp(argv[i], "--plugin") && i + 1 < argc) plugin = argv[++i];
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) target = argv[++i];
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
        else if (!strcmp(argv[i], "--print-config")) show = 1;
        else if (!strcmp(argv[i], "--list-presets")) list = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (argv[i][0] == '-') { usage(stderr); return 2; }
        else if (npos < 4) pos[npos++] = argv[i];
        else { usage(stderr); return 2; }
    }
    if (list) { list_presets(); return 0; }
    if (emit) { emit_conf(plugin, target, input); return 0; }
    if (show) {
        he_preset_clamp(&p);
        he_preset_print(&p, print_line, NULL);
        return 0;
    }
    if (!raw && npos != 2) { usage(stderr); return 2; }

    he_preset_clamp(&p);
    /* HeState carries two tape rings plus the spring tank: heap, not stack. */
    HeState *st = (HeState *)malloc(sizeof(HeState));
    if (!st) { fprintf(stderr, "huruecho: out of memory\n"); return 1; }
    if (he_init(st, fs, 2) != 0) {
        fprintf(stderr, "huruecho: unsupported sample rate %d (44100/48000/96000/192000)\n", fs);
        free(st);
        return 1;
    }
    he_apply(st, &p);

    int rc;
    if (raw) {
        rc = process_raw(st, stdin, stdout, 2) == 0 ? 0 : 1;
        free(st);
        return rc;
    }

    char cmd[2048];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -nostdin -i '%s' -f f32le -acodec pcm_f32le -ac 2 -ar %d -",
             pos[0], fs);
    FILE *pin = popen(cmd, "r");
    if (!pin) { fprintf(stderr, "huruecho: cannot start ffmpeg\n"); free(st); return 1; }
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -v error -nostdin -y -f f32le -ar %d -ac 2 -i - '%s'",
             fs, pos[1]);
    FILE *pout = popen(cmd, "w");
    if (!pout) { pclose(pin); fprintf(stderr, "huruecho: cannot start ffmpeg\n"); free(st); return 1; }
    rc = process_raw(st, pin, pout, 2);
    if (pclose(pin) != 0) rc = -1;
    if (pclose(pout) != 0) rc = -1;
    free(st);
    return rc == 0 ? 0 : 1;
}
