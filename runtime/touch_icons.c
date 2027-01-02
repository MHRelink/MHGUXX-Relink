// Touch control icons: asset lookup in extras/touch-icons/<style>/<icon>.svg (or the APK's assets on Android) and
// on-demand rasterization with NanoSVG. See runtime/touch_icons.h for the API and the icon selection rules.
//
// The module is plain C and links on Linux/Windows/Android. It is the only file compiled with the NanoSVG
// implementation (third_party/nanosvg, unmodified). Quirks of NanoSVG and of the pack's SVGs are handled by rewriting
// the SVG text before parsing: rgba() colors, objectBoundingBox gradient fractions and a few malformed claw paths,
// see preprocess_svg().
#include "touch_icons.h"
#include "touch.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ANDROID__) || defined(__OHOS__)
#include <SDL3/SDL.h>   // (OHOS: the same I/O, so a relative path finds the HAP's rawfile)
#endif

#define NANOSVG_IMPLEMENTATION
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"

// The folder an icon is read from: $MHGU_TOUCH_ICON_DIR when set, else "extras/touch-icons" (source tree, tests run
// from the repo root, a release beside the exe) or "touch-icons" (the APK's assets; SDL looks relative paths up there
// on Android). The first that has the probe icon wins.
#define TOUCH_ICON_ROOT_ENV "MHGU_TOUCH_ICON_DIR"
#define TOUCH_ICON_ROOT_SOURCE "extras/touch-icons"
#define TOUCH_ICON_ROOT_ASSET "touch-icons"
#define TOUCH_ICON_PROBE_NAME "b"

// Every style folder: set * TOUCH_ICON_LOOKS + look, see touch_icons.h.
static const char *const k_style_names[TOUCH_ICON_STYLES] = {
    "white-official-01-bronze",
    "white-official-02-color",
    "white-official-03-bronze-nofire",
    "white-official-04-color-nofire",
    "white-official-05-flat-bronze",
    "white-official-06-flat-color",
    "white-official-07-flat-bronze-nofire",
    "white-official-08-flat-color-nofire",
    "white-hand-drawn-01-bronze",
    "white-hand-drawn-02-color",
    "white-hand-drawn-03-bronze-nofire",
    "white-hand-drawn-04-color-nofire",
    "white-hand-drawn-05-flat-bronze",
    "white-hand-drawn-06-flat-color",
    "white-hand-drawn-07-flat-bronze-nofire",
    "white-hand-drawn-08-flat-color-nofire",
    "official-01-bronze",
    "official-02-color",
    "official-03-bronze-nofire",
    "official-04-color-nofire",
    "official-05-flat-bronze",
    "official-06-flat-color",
    "official-07-flat-bronze-nofire",
    "official-08-flat-color-nofire",
    "hand-drawn-01-bronze",
    "hand-drawn-02-color",
    "hand-drawn-03-bronze-nofire",
    "hand-drawn-04-color-nofire",
    "hand-drawn-05-flat-bronze",
    "hand-drawn-06-flat-color",
    "hand-drawn-07-flat-bronze-nofire",
    "hand-drawn-08-flat-color-nofire",
};

// The weapon abbreviations in the icon names, in actions.h / TouchIconState order (0..13). 14 is the Prowler.
static const char *const k_weapon_abbrev[14] = {
    "gs", "sns", "hammer", "lance", "hbg", "lbg", "ls", "sa", "gl", "bow", "db", "horn", "ig", "cb",
};
enum { TOUCH_ICON_WEAPON_PROWLER = 14, TOUCH_ICON_WEAPON_MAX = 14 };

const char *touch_icon_style_name(int style_id) {
    if (style_id < 0 || style_id >= TOUCH_ICON_STYLES) return NULL;
    return k_style_names[style_id];
}

static bool build_icon_path(const char *root, int style_id, const char *name, char *out, size_t out_size) {
    const char *style = touch_icon_style_name(style_id);
    if (!root || !*root || !style || !name || !*name || !out || out_size == 0) return false;
    int n = snprintf(out, out_size, "%s/%s/%s.svg", root, style, name);
    return n > 0 && (size_t)n < out_size;
}

// Whether a file can be opened for reading (the root probe; only the non-Android and Android file APIs differ).
static bool file_readable(const char *path) {
#if defined(__ANDROID__) || defined(__OHOS__)
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) return false;
    SDL_CloseIO(io);
    return true;
#else
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
#endif
}

static bool root_has_icons(const char *root) {
    char path[2048];
    return build_icon_path(root, 0, TOUCH_ICON_PROBE_NAME, path, sizeof path) && file_readable(path);
}

const char *touch_icon_root(void) {
    const char *env = getenv(TOUCH_ICON_ROOT_ENV);
    if (env && *env) return env;  // honored as given, even if nothing is readable there
    static const char *const candidates[] = { TOUCH_ICON_ROOT_SOURCE, TOUCH_ICON_ROOT_ASSET };
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++) {
        if (root_has_icons(candidates[i])) return candidates[i];
    }
#if defined(__ANDROID__) || defined(__OHOS__)
    return TOUCH_ICON_ROOT_ASSET;
#else
    return TOUCH_ICON_ROOT_SOURCE;
#endif
}

// Reads a whole file into a malloc'd, NUL-terminated buffer (on Android through SDL, so APK assets work); NULL when
// it is missing or unreadable. On Android the APK is only visible through SDL's I/O, not stdio.
static unsigned char *read_file(const char *path, size_t *size) {
    if (size) *size = 0;
    if (!path || !*path) return NULL;
#if defined(__ANDROID__) || defined(__OHOS__)
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) return NULL;
    size_t n = 0;
    void *data = SDL_LoadFile_IO(io, &n, false);
    SDL_CloseIO(io);  // (closeio was false: close it here, success or not)
    if (!data) return NULL;
    unsigned char *buf = (unsigned char *)malloc(n + 1);
    if (!buf) {
        SDL_free(data);
        return NULL;
    }
    if (n) memcpy(buf, data, n);
    buf[n] = '\0';
    SDL_free(data);
    if (size) *size = n;
    return buf;
#else
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long end = ftell(f);
    if (end < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    size_t n = (size_t)end;
    unsigned char *buf = (unsigned char *)malloc(n + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = n ? fread(buf, 1, n, f) : 0;
    fclose(f);
    if (got != n) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    if (size) *size = n;
    return buf;
#endif
}

char *touch_icon_svg(int style_id, const char *name, size_t *size) {
    if (size) *size = 0;
    if (style_id < 0 || style_id >= TOUCH_ICON_STYLES) return NULL;
    if (!name || !*name) return NULL;
    char path[2048];
    if (!build_icon_path(touch_icon_root(), style_id, name, path, sizeof path)) return NULL;
    unsigned char *buf = read_file(path, size);
    return (char *)buf;  // NUL-terminated; *size is the file size without the NUL
}

static bool set_icon_name(char *out, size_t size, const char *name) {
    if (!out || size == 0 || !name) return false;
    size_t n = strlen(name);
    if (n >= size) {
        out[0] = '\0';
        return false;
    }
    memcpy(out, name, n + 1);
    return true;
}

bool touch_icon_for_control(int ctl, const TouchIconState *state, char *out, size_t size) {
    if (out && size) out[0] = '\0';
    if (!out || size == 0) return false;
    static const char *const prowler_type_names[8] = {
        "charisma", "fight", "guard", "assist", "heal", "bomber", "collect", "beast",
    };

    // A NULL state (or a weapon/style outside the known range) is treated as unknown: -1.
    int weapon = -1;
    int style = -1;
    bool drawn = false;
    int ptype = -1;
    bool beast = false;
    if (state) {
        if (state->weapon >= 0 && state->weapon <= TOUCH_ICON_WEAPON_MAX) weapon = state->weapon;
        if (state->style >= 0 && state->style <= 5) style = state->style;  // Guild, Striker, Aerial, Adept, Alchemy, Valor
        drawn = state->drawn;
        if (state->prowler_type >= 0 && state->prowler_type <= 7) ptype = state->prowler_type;
        beast = state->beast;
    }
    bool prowler = weapon == TOUCH_ICON_WEAPON_PROWLER;
    char buf[64];
    const bool hunter = weapon >= 0 && weapon < 14;

    // The style's own X icon (Aerial: jump attack; Adept: just-evade counter; Valor: sheathe-cancel attack); other
    // styles (Guild, Striker, Alchemy, unknown) show the weapon's X icon. Drawn only.
    #define STYLE_X() (style == 2 ? "x-aerial" : style == 3 ? "x-adept" : style == 5 ? "x-valor" : NULL)

    switch (ctl) {
    case TOUCH_CTL_STICK_L:
    case TOUCH_CTL_STICK_R:
        return set_icon_name(out, size, "stick-base");  // the HUD draws stick-knob over it
    case TOUCH_CTL_RSTICK_TOGGLE: return set_icon_name(out, size, "stick-base");  // (the HUD overlays the knob/slash)
    case TOUCH_CTL_DPAD_TOGGLE: return set_icon_name(out, size, "dpad");
    case TOUCH_CTL_LOCK: return set_icon_name(out, size, "lock");  // (the HUD uses lock / lock-on for the state)
    case TOUCH_CTL_CHAT: return set_icon_name(out, size, "stick-base");  // (the HUD draws a speech bubble over this base)
    case TOUCH_CTL_COMBO1:
    case TOUCH_CTL_COMBO2:
    case TOUCH_CTL_COMBO3:
    case TOUCH_CTL_COMBO4:
    case TOUCH_CTL_COMBO5:
    case TOUCH_CTL_COMBO6:
        return set_icon_name(out, size, "stick-base");  // (the HUD draws the combo label over this base)

    case TOUCH_CTL_A:
        if (weapon < 0) return set_icon_name(out, size, "a-gs");
        if (prowler) {
            if (ptype == 7 && beast) return set_icon_name(out, size, "nyan-a-beast");
            if (ptype == 3 || ptype == 4 || ptype == 6) return set_icon_name(out, size, "nyan-a-3");  // Assist / Heal / Collect
            return set_icon_name(out, size, "nyan-a");
        }
        if (hunter && !drawn) return set_icon_name(out, size, "a-gather");  // sheathed: interact / gather
        snprintf(buf, sizeof buf, "a-%s", k_weapon_abbrev[weapon]);
        return set_icon_name(out, size, buf);

    case TOUCH_CTL_X:
        if (weapon < 0) return set_icon_name(out, size, "x-gs");
        if (prowler) return set_icon_name(out, size, ptype == 7 && beast ? "nyan-x-beast" : "nyan-x");
        if (hunter && !drawn) return set_icon_name(out, size, "x-draw");  // sheathed: drawing attack
        if (STYLE_X()) return set_icon_name(out, size, STYLE_X());
        snprintf(buf, sizeof buf, "x-%s", k_weapon_abbrev[weapon]);
        return set_icon_name(out, size, buf);

    case TOUCH_CTL_XA:
        if (weapon < 0) return set_icon_name(out, size, "x-gs");  // (the pack has no xa-gs fallback rule; see header)
        if (prowler) return set_icon_name(out, size, ptype == 7 && beast ? "nyan-xa-beast" : "nyan-xa");
        if (hunter && !drawn) return set_icon_name(out, size, "rxa-draw");  // sheathed: R+X+A special draw (prompt in the icon)
        if (weapon == 2 || weapon == 12) {  // Hammer and Insect Glaive have no X+A while drawn: their X icon
            if (STYLE_X()) return set_icon_name(out, size, STYLE_X());
            snprintf(buf, sizeof buf, "x-%s", k_weapon_abbrev[weapon]);
        } else {
            snprintf(buf, sizeof buf, "xa-%s", k_weapon_abbrev[weapon]);
        }
        return set_icon_name(out, size, buf);

    case TOUCH_CTL_Y:
        if (prowler && ptype >= 0) {
            snprintf(buf, sizeof buf, "nyan-y-%s", prowler_type_names[ptype]);
            return set_icon_name(out, size, buf);
        }
        if (hunter) {
            if (!drawn) return set_icon_name(out, size, "y-item");  // sheathed: use the item
            if (style == 5) return set_icon_name(out, size, "y-valor");  // Valor: sheathe stance continues
        }
        return set_icon_name(out, size, prowler ? "nyan-y" : "y");

    case TOUCH_CTL_B:
        if (prowler) return set_icon_name(out, size, ptype == 5 ? "nyan-b-just" : "nyan-b-air");  // Bomber: Just Evade
        if (hunter && !drawn) return set_icon_name(out, size, "b");  // sheathed: a plain roll, whatever the style
        switch (style) {
        case 1: return set_icon_name(out, size, "b-striker");
        case 2: return set_icon_name(out, size, "b-aerial");
        case 3: return set_icon_name(out, size, "b-adept");
        case 5: return set_icon_name(out, size, "b-valor");
        default: return set_icon_name(out, size, "b");  // Guild, Alchemy, unknown
        }

    case TOUCH_CTL_R:
        if (prowler) {
            if (ptype == 7 && beast) return set_icon_name(out, size, "nyan-r-beast");
            if (ptype == 2) return set_icon_name(out, size, "nyan-r-just");  // Guard: Just Guard
            return set_icon_name(out, size, "nyan-r");
        }
        if (drawn && weapon >= 0) {
            snprintf(buf, sizeof buf, "r-%s", k_weapon_abbrev[weapon]);
            return set_icon_name(out, size, buf);
        }
        return set_icon_name(out, size, "r");  // sheathed or unknown weapon

    case TOUCH_CTL_L: return set_icon_name(out, size, "l");
    case TOUCH_CTL_ZL: return set_icon_name(out, size, "zl");
    case TOUCH_CTL_ZR: return set_icon_name(out, size, "zr");
    case TOUCH_CTL_PLUS: return set_icon_name(out, size, "plus");
    case TOUCH_CTL_MINUS: return set_icon_name(out, size, "minus");
    case TOUCH_CTL_DPAD: return set_icon_name(out, size, "dpad");
    case TOUCH_CTL_L3: return set_icon_name(out, size, "l3");
    case TOUCH_CTL_R3: return set_icon_name(out, size, "r3");
    case TOUCH_CTL_AUTORUN: return set_icon_name(out, size, "autorun");
    case TOUCH_CTL_HOME: return set_icon_name(out, size, "home");
    case TOUCH_CTL_CAPTURE: return set_icon_name(out, size, "capture");
    case TOUCH_CTL_ANVIL: return set_icon_name(out, size, "anvil");

    default:
        return false;  // unknown control (or TOUCH_CTL_COUNT)
    }
}

// Case-sensitive substring search in a length-delimited buffer.
static bool contains_bytes(const char *hay, size_t hay_len, const char *needle) {
    size_t n = strlen(needle);
    if (n == 0 || hay_len < n) return false;
    for (size_t i = 0; i + n <= hay_len; i++) {
        if (memcmp(hay + i, needle, n) == 0) return true;
    }
    return false;
}

// The '>' that closes an XML start tag (skipping quoted attribute values), or NULL.
static const char *find_tag_end(const char *start, const char *end) {
    char quote = 0;
    for (const char *p = start; p < end; p++) {
        if (quote) {
            if (*p == quote) quote = 0;
        } else if (*p == '"' || *p == '\'') {
            quote = *p;
        } else if (*p == '>') {
            return p;
        }
    }
    return NULL;
}

// NanoSVG's nsvg__parseCoordinateRaw() reads a plain gradient coordinate as a user-space value and only maps
// percentages through the shape's bounding box. SVG's default gradientUnits is objectBoundingBox, where plain
// numbers are fractions of the box, and the icon pack writes its gradients that way: x1="0" y1="0" x2="1"
// y2="1", cx=".4" cy=".32" r=".8", cx=".5" cy="1" r=".8". Without help NanoSVG would span user space 0..1 (so
// almost the whole icon falls past the last stop). Rewrite those fractions to percentages (times 100) in
// <linearGradient>/<radialGradient> start tags so NanoSVG maps them through the bounding box as SVG says.
// Gradients that already use units/percentages or gradientUnits="userSpaceOnUse" are copied unchanged.
static bool append_gradient_tag(const char *tag, size_t tag_len, char *out, size_t cap, size_t *o_ptr) {
    static const char *const coords[] = { "x1", "y1", "x2", "y2", "cx", "cy", "r", "fx", "fy" };
    size_t o = *o_ptr;
    if (contains_bytes(tag, tag_len, "gradientUnits=\"userSpaceOnUse\"")) {
        if (tag_len > cap - o) return false;
        memcpy(out + o, tag, tag_len);
        *o_ptr = o + tag_len;
        return true;
    }
    size_t i = 0;
    while (i < tag_len) {
        bool rewritten = false;
        if (i > 0 && isspace((unsigned char)tag[i - 1])) {
            for (size_t k = 0; k < sizeof coords / sizeof coords[0]; k++) {
                size_t n = strlen(coords[k]);
                if (i + n + 2 > tag_len || memcmp(tag + i, coords[k], n) != 0 || tag[i + n] != '=' || tag[i + n + 1] != '"') {
                    continue;
                }
                const char *v = tag + i + n + 2;
                const char *vend = (const char *)memchr(v, '"', (size_t)(tag + tag_len - v));
                if (!vend) return false;
                size_t vlen = (size_t)(vend - v);
                if (vlen == 0 || vlen >= 31) return false;
                char num[32];
                memcpy(num, v, vlen);
                num[vlen] = '\0';
                bool plain = true;  // a bare number (fraction of the bounding box), not "50%" or "12px"
                for (size_t q = 0; q < vlen; q++) {
                    char c = num[q];
                    if (!(isdigit((unsigned char)c) || c == '.' || c == '+' || c == '-')) {
                        plain = false;
                        break;
                    }
                }
                if (!plain) break;  // copy this attribute as it is (char by char)
                if (o + n + 2 + 24 > cap) return false;
                memcpy(out + o, tag + i, n + 2);
                o += n + 2;
                int wrote = snprintf(out + o, cap - o, "%.6g%%\"", strtod(num, NULL) * 100.0);
                if (wrote < 0 || (size_t)wrote >= cap - o) return false;
                o += (size_t)wrote;
                i = (size_t)(vend - tag) + 1;
                rewritten = true;
                break;
            }
        }
        if (rewritten) continue;
        if (o + 1 >= cap) return false;
        out[o++] = tag[i++];
    }
    *o_ptr = o;
    return true;
}

// SVG path data's argument count per command (M/m, L/l, ...), or -1 for a non-command character.
static int path_args_for(char cmd) {
    switch (cmd) {
    case 'M': case 'm': case 'L': case 'l': case 'T': case 't': return 2;
    case 'H': case 'h': case 'V': case 'v': return 1;
    case 'C': case 'c': return 6;
    case 'S': case 's': case 'Q': case 'q': return 4;
    case 'A': case 'a': return 7;
    case 'Z': case 'z': return 0;
    default: return -1;
    }
}

// One SVG number at s[0..len) ("12", "-3.5", ".4", "10e-6", ...): returns its length, or 0 when there is none.
static size_t svg_number_len(const char *s, size_t len) {
    size_t i = 0;
    if (i < len && (s[i] == '+' || s[i] == '-')) i++;
    bool digits = false;
    while (i < len && isdigit((unsigned char)s[i])) {
        i++;
        digits = true;
    }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && isdigit((unsigned char)s[i])) {
            i++;
            digits = true;
        }
    }
    if (!digits) return 0;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        if (j < len && (s[j] == '+' || s[j] == '-')) j++;
        size_t k = j;
        while (k < len && isdigit((unsigned char)s[k])) k++;
        if (k > j) i = k;  // (otherwise the 'e' is an error at the next token)
    }
    return i;
}

// One argument group of a path command at d[0..len): its consumed length, or 0 when an argument is missing/invalid.
static size_t path_group_len(const char *d, size_t len, char cmd) {
    int need = path_args_for(cmd);
    size_t i = 0;
    for (int arg = 0; arg < need; arg++) {
        while (i < len && (isspace((unsigned char)d[i]) || d[i] == ',')) i++;
        if (i >= len) return 0;
        if (cmd == 'A' || cmd == 'a') {
            if (arg == 3 || arg == 4) {  // the large-arc and sweep flags are single 0/1 digits, possibly joined
                if (d[i] != '0' && d[i] != '1') return 0;
                i++;
                continue;
            }
        }
        size_t n = svg_number_len(d + i, len - i);
        if (n == 0) return 0;
        i += n;
    }
    return i;
}

// Strict SVG path-data syntax check. When the data is malformed, *valid_prefix is the length of the longest prefix
// that ends after a complete command/argument group (what other SVG renderers draw before giving up).
// NanoSVG's path parser is lenient: a Q command short of an argument makes it reinterpret the next command letter as
// a number, which turns a broken trailing path into a shape. The pack's nyan-x, nyan-x-beast and nyan-xa-beast have
// two broken claw paths each (their generator wrote "Q-1 -17 -29" where it meant "Q-1 -1 7 -29"); the valid-prefix
// truncation below makes NanoSVG draw the same two claws rsvg, resvg and the pack's preview.png show.
static bool check_path_data(const char *d, size_t len, size_t *valid_prefix) {
    size_t i = 0, last_ok = 0;
    if (valid_prefix) *valid_prefix = 0;
    while (true) {
        while (i < len && (isspace((unsigned char)d[i]) || d[i] == ',')) i++;
        if (i >= len) break;
        char cmd = d[i];
        if (path_args_for(cmd) < 0) {
            if (valid_prefix) *valid_prefix = last_ok;
            return false;
        }
        i++;
        if (cmd == 'Z' || cmd == 'z') {
            last_ok = i;  // takes no arguments; a following number is an error
            continue;
        }
        size_t n = path_group_len(d + i, len - i, cmd);
        if (n == 0) {
            if (valid_prefix) *valid_prefix = last_ok;
            return false;
        }
        i += n;
        last_ok = i;
        // Implicit repetitions: M/m's extra pairs are line-tos, others repeat their own command.
        char repeat = cmd == 'M' ? 'L' : cmd == 'm' ? 'l' : cmd;
        while (true) {
            while (i < len && (isspace((unsigned char)d[i]) || d[i] == ',')) i++;
            if (i >= len || path_args_for(d[i]) >= 0) break;
            size_t more = path_group_len(d + i, len - i, repeat);
            if (more == 0) {
                if (valid_prefix) *valid_prefix = last_ok;
                return false;
            }
            i += more;
            last_ok = i;
        }
    }
    if (valid_prefix) *valid_prefix = last_ok;
    return true;
}

// The white icon sets spell their translucent base colors as fill="rgba(14,14,14,0.38)" and
// stroke="rgba(4,4,4,0.45)"; stock NanoSVG has no rgba() syntax (its rgb() parser would read rgba as gray), so rewrite
//   fill="rgba(r,g,b,a)"   -> fill="rgb(r,g,b)" fill-opacity="a"
//   stroke="rgba(r,g,b,a)" -> stroke="rgb(r,g,b)" stroke-opacity="a"
// in a run of SVG text. Returns false on malformed input or overflow.
static bool append_rgba_text(const char *src, size_t len, char *out, size_t cap, size_t *o_ptr) {
    size_t o = *o_ptr, i = 0;
    while (i < len) {
        const char *attr = NULL;
        size_t prefix = 0;
        if (i + 11 <= len && memcmp(src + i, "fill=\"rgba(", 11) == 0) {
            attr = "fill";
            prefix = 11;
        } else if (i + 13 <= len && memcmp(src + i, "stroke=\"rgba(", 13) == 0) {
            attr = "stroke";
            prefix = 13;
        }
        if (!attr) {
            if (o + 1 >= cap) return false;
            out[o++] = src[i++];
            continue;
        }

        // Inside rgba(...): r,g,b then the alpha after the last comma.
        const char *content = src + i + prefix;
        const char *close = (const char *)memchr(content, ')', len - (size_t)(content - src));
        if (!close) return false;
        const char *last_comma = NULL;
        for (const char *q = content; q < close; q++) {
            if (*q == ',') last_comma = q;
        }
        if (!last_comma) return false;
        const char *rgb_end = last_comma;
        while (rgb_end > content && isspace((unsigned char)rgb_end[-1])) rgb_end--;
        const char *alpha = last_comma + 1;
        const char *alpha_end = close;
        while (alpha < alpha_end && isspace((unsigned char)*alpha)) alpha++;
        while (alpha_end > alpha && isspace((unsigned char)alpha_end[-1])) alpha_end--;
        if (rgb_end <= content || alpha >= alpha_end) return false;

        // attr="rgb(r,g,b)" attr-opacity="a"; the original closing ')' and '"' are consumed below.
        int wrote = snprintf(out + o, cap - o, "%s=\"rgb(", attr);
        if (wrote < 0 || (size_t)wrote >= cap - o) return false;
        o += (size_t)wrote;
        if ((size_t)(rgb_end - content) >= cap - o) return false;
        memcpy(out + o, content, (size_t)(rgb_end - content));
        o += (size_t)(rgb_end - content);
        wrote = snprintf(out + o, cap - o, ")\" %s-opacity=\"", attr);
        if (wrote < 0 || (size_t)wrote >= cap - o) return false;
        o += (size_t)wrote;
        if ((size_t)(alpha_end - alpha) >= cap - o) return false;
        memcpy(out + o, alpha, (size_t)(alpha_end - alpha));
        o += (size_t)(alpha_end - alpha);
        out[o++] = '"';

        i = (size_t)(close - src) + 1;
        if (i < len && src[i] == '"') i++;
    }
    *o_ptr = o;
    return true;
}

// A <path ...> start tag: if its d="..." is malformed, keep only the valid prefix (see check_path_data()); the
// tag's other attributes are kept (and its rgba() colors rewritten like everywhere else).
static bool append_path_tag(const char *tag, size_t tag_len, char *out, size_t cap, size_t *o_ptr) {
    const char *val = NULL, *vend = NULL;
    for (size_t i = 1; i + 3 < tag_len; i++) {
        if (isspace((unsigned char)tag[i - 1]) && tag[i] == 'd' && tag[i + 1] == '=' && tag[i + 2] == '"') {
            val = tag + i + 3;
            vend = (const char *)memchr(val, '"', (size_t)(tag + tag_len - val));
            if (!vend) return false;
            break;
        }
    }
    if (!val) return append_rgba_text(tag, tag_len, out, cap, o_ptr);
    size_t vlen = (size_t)(vend - val);
    size_t prefix = 0;
    if (check_path_data(val, vlen, &prefix) || prefix >= vlen) return append_rgba_text(tag, tag_len, out, cap, o_ptr);
    size_t head = (size_t)(val - tag);
    size_t tail_start = (size_t)(vend - tag) + 1;
    size_t tail = tag_len - tail_start;
    if (!append_rgba_text(tag, head, out, cap, o_ptr)) return false;
    if (!append_rgba_text(val, prefix, out, cap, o_ptr)) return false;
    if (*o_ptr + 1 >= cap) return false;
    out[(*o_ptr)++] = '"';
    return append_rgba_text(tag + tail_start, tail, out, cap, o_ptr);
}

// Rewrites the icon SVGs before nsvgParse(): rgba() colors (append_rgba_text), gradient coordinate fractions
// (append_gradient_tag) and the pack's few malformed path data strings (append_path_tag). Everything else (including
// the SPDX comment and <title>) is copied as it is: NanoSVG skips comments and doesn't know <title>, both harmless.
static char *preprocess_svg(const char *src, size_t len, size_t *out_size) {
    if (out_size) *out_size = 0;
    if (!src) return NULL;

    // Count the rgba() rewrites and size the output: each grows the text by at most 16 bytes; the gradient tags
    // gain at most a few bytes each (the pack's icons have 5, i.e. < 40 bytes in all; 1 KiB is plenty of slack).
    size_t rgba_count = 0;
    for (size_t i = 0; i + 5 <= len; i++) {
        if (memcmp(src + i, "rgba(", 5) == 0) rgba_count++;
    }
    if (rgba_count > (SIZE_MAX - len - 1024) / 32) return NULL;
    size_t cap = len + rgba_count * 32 + 1024;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;

    size_t i = 0, o = 0;
    while (i < len) {
        // <path> start tags: truncate malformed path data to its valid prefix.
        if (src[i] == '<' && i + 5 <= len && memcmp(src + i, "<path", 5) == 0 &&
            (i + 5 == len || isspace((unsigned char)src[i + 5]) || src[i + 5] == '>' || src[i + 5] == '/')) {
            const char *tag_end = find_tag_end(src + i, src + len);
            if (!tag_end) {
                free(out);
                return NULL;
            }
            size_t tag_len = (size_t)(tag_end - (src + i)) + 1;
            if (!append_path_tag(src + i, tag_len, out, cap, &o)) {
                free(out);
                return NULL;
            }
            i += tag_len;
            continue;
        }

        // Gradient start tags: rewrite bare coordinate fractions to percentages.
        if (src[i] == '<' && i + 15 <= len &&
            (memcmp(src + i, "<linearGradient", 15) == 0 || memcmp(src + i, "<radialGradient", 15) == 0) &&
            (i + 15 == len || isspace((unsigned char)src[i + 15]) || src[i + 15] == '>' || src[i + 15] == '/')) {
            const char *tag_end = find_tag_end(src + i, src + len);
            if (!tag_end) {
                free(out);
                return NULL;
            }
            size_t tag_len = (size_t)(tag_end - (src + i)) + 1;
            if (!append_gradient_tag(src + i, tag_len, out, cap, &o)) {
                free(out);
                return NULL;
            }
            i += tag_len;
            continue;
        }

        // Everything else: a chunk up to the next '<', with its fill/stroke rgba() colors rewritten. (A tag's
        // attributes belong to the chunk that starts at its '<', so circles, rects, groups, etc. are covered.)
        size_t chunk_end = i + 1;
        while (chunk_end < len && src[chunk_end] != '<') chunk_end++;
        if (!append_rgba_text(src + i, chunk_end - i, out, cap, &o)) {
            free(out);
            return NULL;
        }
        i = chunk_end;
    }
    out[o] = '\0';
    if (out_size) *out_size = o;
    return out;
}

unsigned char *touch_icon_raster(int style_id, const char *name, int pixels, int *w, int *h) {
    if (w) *w = 0;
    if (h) *h = 0;
    if (style_id < 0 || style_id >= TOUCH_ICON_STYLES) return NULL;
    if (!name || !*name) return NULL;
    if (pixels <= 0 || pixels > INT_MAX / 4) return NULL;  // (stride pixels*4 is an int)
    size_t npix = (size_t)pixels;
    if (npix > SIZE_MAX / 4 / npix) return NULL;

    size_t svg_size = 0;
    char *svg = touch_icon_svg(style_id, name, &svg_size);
    if (!svg) return NULL;
    size_t pre_size = 0;
    char *pre = preprocess_svg(svg, svg_size, &pre_size);
    free(svg);
    if (!pre) return NULL;

    NSVGimage *image = nsvgParse(pre, "px", 96.0f);
    free(pre);
    if (!image) return NULL;
    float iw = image->width, ih = image->height;
    if (!(iw > 0.0f) || !(ih > 0.0f) || !isfinite(iw) || !isfinite(ih)) {
        nsvgDelete(image);
        return NULL;
    }

    // Fit the SVG's viewBox into the pixels x pixels square, keeping its aspect (the icons are all 128x128, so this
    // is an exact fit; a non-square one is centered), on a transparent background. nsvgRasterize zeroes the buffer
    // and leaves straight (non-premultiplied) RGBA, rows top down.
    unsigned char *px = (unsigned char *)calloc(npix * npix * 4, 1);
    if (!px) {
        nsvgDelete(image);
        return NULL;
    }
    NSVGrasterizer *rast = nsvgCreateRasterizer();
    if (!rast) {
        free(px);
        nsvgDelete(image);
        return NULL;
    }
    float scale = (float)pixels / (iw > ih ? iw : ih);
    float tx = ((float)pixels - iw * scale) * 0.5f;
    float ty = ((float)pixels - ih * scale) * 0.5f;
    nsvgRasterize(rast, image, tx, ty, scale, px, pixels, pixels, pixels * 4);
    nsvgDeleteRasterizer(rast);
    nsvgDelete(image);

    if (w) *w = pixels;
    if (h) *h = pixels;
    return px;
}
