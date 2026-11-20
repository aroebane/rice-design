/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _XOPEN_SOURCE 700 /* realpath */
#define _POSIX_C_SOURCE 200809L
#include <rice-ini/rice-ini.h>

#include <stdint.h>

#include <math.h>
#include <rice-design/rice-design.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CHAIN 8
#define PATHLEN 4096
#define FAMILIES RICEDES_FAMILY_COUNT
#define SLOTS 7

typedef struct {
    char **v;
    size_t n, cap;
} strlist;

typedef struct {
    int set, full;
    double v;
} len_t;

typedef struct {
    ricedes_treatment_t tr;
    len_t len;
} corner_t;

typedef struct {
    ricedes_treatment_t shape;
    int asymmetric;
    len_t radius, chamfer, cut;
    corner_t corner[4];
} family_t;

struct ricedes {
    char *name, *path, *font;
    ricedes_preset_t preset;
    len_t slot[SLOTS];
    family_t fam[FAMILIES];
    int metric_set[RICEDES_METRIC_COUNT], metric[RICEDES_METRIC_COUNT];
    strlist chain, diag[RICEDES_D_COUNT], *dump;
};

static const char *const k_family[FAMILIES] = {
    "window", "frame",   "surface", "dialog",    "headerbar", "button",   "input",
    "menu",   "popover", "tooltip", "tab",       "row",       "badge",    "indicator",
    "check",  "radio",   "switch",  "scrollbar", "slider",    "progress", "focus",
};
static const char *const k_treatment[] = {
    "unset",
    "sharp",
    "rounded",
    "chamfered",
    "cut",
    "capsule",
};
static const char *const k_preset[] = {
    "none",
    "sharp",
    "rounded",
    "chamfered",
    "cut",
    "asymmetric",
    "capsule",
    "adaptive",
};
static const char *const k_slot[SLOTS] = {"none", "xs", "sm", "md", "lg", "xl", "xxl"};
static const double k_slot_default[SLOTS] = {0, 2, 4, 7, 11, 16, 22};
/* The slot a family reads when nothing names a radius; -1 asks for a pill. */
static const int k_family_slot[FAMILIES] = {
    4, 2, 3, 4, 3, 2, 2, 2, 3, 2, 2, 1, -1, -1, 1, -1, -1, -1, -1, -1, 2,
};
static const char *const k_corner_key[4] = {"TopLeft", "TopRight", "BottomRight", "BottomLeft"};
static const struct {
    const char *section, *key;
    int lo, hi;
} k_metric[RICEDES_METRIC_COUNT] = {
    {"Border", "Width", 0, 8},
    {"Metrics", "Spacing", 0, 64},
    {"Metrics", "Padding", 0, 64},
    {"Metrics", "ControlHeight", 12, 128},
    {"Metrics", "ScrollBarWidth", 4, 64},
    {"Metrics", "IndicatorSize", 8, 64},
    {"Metrics", "FocusWidth", 0, 8},
    {"Metrics", "FocusOffset", -4, 8},
};

const char *ricedes_family_name(ricedes_family_t f)
{
    return (unsigned)f < FAMILIES ? k_family[f] : "?";
}
const char *ricedes_treatment_name(ricedes_treatment_t t)
{
    return (unsigned)t <= RICEDES_TR_CAPSULE ? k_treatment[t] : "?";
}
const char *ricedes_preset_name(ricedes_preset_t p)
{
    return (unsigned)p <= RICEDES_PRESET_ADAPTIVE ? k_preset[p] : "?";
}
const char *ricedes_slot_name(int slot)
{
    return slot >= 0 && slot < SLOTS ? k_slot[slot] : "?";
}

/* ---------------------------------------------------------------- small helpers */

static char *dup_str(const char *s)
{
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (p)
        memcpy(p, s, n + 1);
    return p;
}

/* Adds a line unless an identical one is already there: the engine asks for a family once per
 * rule that uses it, and a repeated line says nothing new. */
static void add_unique(strlist *l, const char *line)
{
    size_t i;
    char **nv;
    for (i = 0; i < l->n; ++i)
        if (strcmp(l->v[i], line) == 0)
            return;
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 8;
        nv = (char **)realloc((void *)l->v, cap * sizeof *nv);
        if (!nv)
            return;
        l->v = nv;
        l->cap = cap;
    }
    l->v[l->n] = dup_str(line);
    if (l->v[l->n])
        l->n++;
}

static void list_clear(strlist *l)
{
    size_t i;
    for (i = 0; i < l->n; ++i)
        free(l->v[i]);
    free((void *)l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

static void say(ricedes_t *d, ricedes_diag_t kind, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    add_unique(&d->diag[kind], buf);
}

static const char *base_name(const char *file)
{
    const char *s = strrchr(file, '/');
    return s ? s + 1 : file;
}

static int find_name(const char *const *tab, int n, const char *v)
{
    int i;
    for (i = 0; i < n; ++i)
        if (strcmp(tab[i], v) == 0)
            return i;
    return -1;
}

/* "12", "12px", "12.5" or "full"; clamps and reports a value outside 0..RICEDES_MAX_LENGTH. */
static int parse_len(ricedes_t *d, const char *txt, len_t *out, const char *where, const char *file)
{
    char t[64];
    size_t n;
    double v;
    while (*txt == ' ' || *txt == '\t')
        txt++;
    n = strlen(txt);
    while (n && (txt[n - 1] == ' ' || txt[n - 1] == '\t'))
        n--;
    if (n == 0 || n >= sizeof t) {
        say(d, RICEDES_D_PROBLEMS, "%s: %s: not a length", base_name(file), where);
        return 0;
    }
    memcpy(t, txt, n);
    t[n] = 0;
    if (strcmp(t, "full") == 0) {
        out->set = out->full = 1;
        out->v = 0;
        return 1;
    }
    if (n > 2 && strcmp(t + n - 2, "px") == 0)
        t[n - 2] = 0;
    if (!riceini_to_double(t, &v) || !isfinite(v)) {
        say(d,
            RICEDES_D_PROBLEMS,
            "%s: %s: not a length (a number of px, or full)",
            base_name(file),
            where);
        return 0;
    }
    if (v < 0 || v > RICEDES_MAX_LENGTH) {
        double c = v < 0 ? 0 : RICEDES_MAX_LENGTH;
        say(d,
            RICEDES_D_CLAMPS,
            "%s: %s: %s moved to %g px (valid 0..%d)",
            base_name(file),
            where,
            txt,
            c,
            (int)RICEDES_MAX_LENGTH);
        v = c;
    }
    out->set = 1;
    out->full = 0;
    out->v = v;
    return 1;
}

/* "<treatment> [px]". Returns 1 on a valid value; *has_size says whether a size followed. */
static int parse_treatment(const char *txt, ricedes_treatment_t *tr, double *size, int *has_size)
{
    char buf[64], *w[3];
    int nw = 0, k;
    char *p;
    size_t n = strlen(txt);
    if (n >= sizeof buf) {
        return 0;
    }
    memcpy(buf, txt, n + 1);
    /* Split on blanks, ',' and ':'; at most three words, a fourth is "too many". */
    for (p = buf; *p;) {
        if (strchr(" \t,:", *p)) {
            *p++ = 0;
            continue;
        }
        if (nw == 3) {
            return 0;
        }
        w[nw++] = p;
        while (*p && !strchr(" \t,:", *p)) {
            p++;
        }
    }
    *has_size = 0;
    if (nw < 1 || nw > 2)
        return 0;
    k = find_name(k_treatment, 6, strcmp(w[0], "rect") == 0 ? "sharp" : w[0]);
    if (k <= 0)
        return 0;
    *tr = (ricedes_treatment_t)k;
    if (nw == 2) {
        double v;
        size_t m = strlen(w[1]);
        if (m > 2 && strcmp(w[1] + m - 2, "px") == 0)
            w[1][m - 2] = 0;
        if (!riceini_to_double(w[1], &v) || !(v >= 0) || v > RICEDES_MAX_LENGTH)
            return 0;
        *size = v;
        *has_size = 1;
    }
    return 1;
}

/* ---------------------------------------------------------------- known keys */

static const char *const k_design_keys[] = {
    "Design:Name",
    "Design:Schema",
    "Design:Family",
    "Design:Inherits",
    "Radius:none",
    "Radius:xs",
    "Radius:sm",
    "Radius:md",
    "Radius:lg",
    "Radius:xl",
    "Radius:xxl",
    "Border:Width",
    "Metrics:Spacing",
    "Metrics:Padding",
    "Metrics:ControlHeight",
    "Metrics:ScrollBarWidth",
    "Metrics:IndicatorSize",
    "Metrics:FocusWidth",
    "Metrics:FocusOffset",
    "Typography:General",
    NULL,
};
static const char *const k_shape_keys[] = {
    "Shape",
    "Radius",
    "Chamfer",
    "Cut",
    "TopLeft",
    "TopRight",
    "BottomRight",
    "BottomLeft",
    NULL,
};

static int known(const char *section, const char *key)
{
    char id[160];
    int i;
    if (strncmp(section, "Shape.", 6) == 0) {
        if (find_name(k_family, FAMILIES, section + 6) < 0)
            return 0;
        for (i = 0; k_shape_keys[i]; ++i)
            if (strcmp(k_shape_keys[i], key) == 0)
                return 1;
        return 0;
    }
    if (snprintf(id, sizeof id, "%s:%s", section, key) >= (int)sizeof id)
        return 0;
    for (i = 0; k_design_keys[i]; ++i)
        if (strcmp(k_design_keys[i], id) == 0)
            return 1;
    return 0;
}

/* ---------------------------------------------------------------- apply */

static void apply_family(ricedes_t *d, const riceini_t *ini, int f, const char *file)
{
    char sec[64], where[96];
    family_t *sp = &d->fam[f];
    const char *v;
    int i;
    struct {
        const char *key;
        len_t *dst;
    } lens[3];
    (void)snprintf(sec, sizeof sec, "Shape.%s", k_family[f]);
    lens[0].key = "Radius";
    lens[0].dst = &sp->radius;
    lens[1].key = "Chamfer";
    lens[1].dst = &sp->chamfer;
    lens[2].key = "Cut";
    lens[2].dst = &sp->cut;
    v = riceini_get(ini, sec, "Shape");
    if (v && *v) {
        ricedes_treatment_t tr;
        double sz;
        int hs;
        while (*v == ' ')
            v++;
        if (strcmp(v, "asymmetric") == 0) {
            sp->asymmetric = 1;
        } else if (parse_treatment(v, &tr, &sz, &hs) && !hs) {
            sp->shape = tr;
            sp->asymmetric = 0;
        } else {
            say(d,
                RICEDES_D_PROBLEMS,
                "%s: [%s] Shape: expected sharp, rounded, chamfered, cut, capsule or asymmetric",
                base_name(file),
                sec);
        }
    }
    for (i = 0; i < 3; ++i) {
        v = riceini_get(ini, sec, lens[i].key);
        if (v && *v) {
            (void)snprintf(where, sizeof where, "[%s] %s", sec, lens[i].key);
            (void)parse_len(d, v, lens[i].dst, where, file);
        }
    }
    for (i = 0; i < 4; ++i) {
        v = riceini_get(ini, sec, k_corner_key[i]);
        if (v && *v) {
            ricedes_treatment_t tr;
            double sz = 0;
            int hs;
            if (parse_treatment(v, &tr, &sz, &hs)) {
                sp->corner[i].tr = tr;
                if (hs) {
                    sp->corner[i].len.set = 1;
                    sp->corner[i].len.full = 0;
                    sp->corner[i].len.v = sz;
                }
                sp->asymmetric = 1;
            } else {
                say(d,
                    RICEDES_D_PROBLEMS,
                    "%s: [%s] %s: expected \"<treatment> [px]\"",
                    base_name(file),
                    sec,
                    k_corner_key[i]);
            }
        }
    }
}

static void report_unknown(ricedes_t *d, const riceini_t *ini, const char *file, int design_file)
{
    size_t i;
    for (i = 0; i < riceini_entry_count(ini); ++i) {
        const char *sec = riceini_entry_section(ini, i), *key = riceini_entry_key(ini, i);
        /* The config's other sections belong to the engine's own reader. */
        if (!design_file && strncmp(sec, "Shape.", 6) != 0)
            continue;
        if (!known(sec, key))
            say(d, RICEDES_D_UNKNOWN, "[%s] %s (%s)", sec, key, base_name(file));
    }
}

static void apply_head(ricedes_t *d, const riceini_t *ini, const char *file)
{
    const char *v = riceini_get(ini, "Design", "Family");
    if (v && *v) {
        int k = find_name(k_preset, 8, v);
        if (k > 0) {
            d->preset = (ricedes_preset_t)k;
        } else {
            say(d,
                RICEDES_D_PROBLEMS,
                "%s: [Design] Family: unknown preset \"%s\"",
                base_name(file),
                v);
        }
    }
    v = riceini_get(ini, "Design", "Schema");
    if (v && strcmp(v, "1") != 0) {
        say(d,
            RICEDES_D_PROBLEMS,
            "%s: [Design] Schema: this library reads schema 1, got \"%s\"",
            base_name(file),
            v);
    }
}

static void apply_slots(ricedes_t *d, const riceini_t *ini, const char *file)
{
    char where[96];
    int i;
    for (i = 0; i < SLOTS; ++i) {
        const char *v = riceini_get(ini, "Radius", k_slot[i]);
        len_t l = {0, 0, 0};
        if (!v || !*v) {
            continue;
        }
        (void)snprintf(where, sizeof where, "[Radius] %s", k_slot[i]);
        if (!parse_len(d, v, &l, where, file)) {
            continue;
        }
        if (l.full) {
            say(d,
                RICEDES_D_PROBLEMS,
                "%s: %s: full is per component, not a slot value",
                base_name(file),
                where);
        } else {
            d->slot[i] = l;
        }
    }
}

static void apply_one_metric(ricedes_t *d, const char *v, int i, const char *file)
{
    int64_t n;
    if (!riceini_to_int(v, &n)) {
        say(d,
            RICEDES_D_PROBLEMS,
            "%s: [%s] %s: not an integer",
            base_name(file),
            k_metric[i].section,
            k_metric[i].key);
        return;
    }
    if (n < k_metric[i].lo || n > k_metric[i].hi) {
        int c = n < k_metric[i].lo ? k_metric[i].lo : k_metric[i].hi;
        say(d,
            RICEDES_D_CLAMPS,
            "%s: [%s] %s: %lld moved to %d (valid %d..%d)",
            base_name(file),
            k_metric[i].section,
            k_metric[i].key,
            (long long)n,
            c,
            k_metric[i].lo,
            k_metric[i].hi);
        n = c;
    }
    d->metric_set[i] = 1;
    d->metric[i] = (int)n;
}

static void apply_design_file(ricedes_t *d, const riceini_t *ini, const char *file)
{
    const char *v;
    int i;
    apply_head(d, ini, file);
    apply_slots(d, ini, file);
    for (i = 0; i < RICEDES_METRIC_COUNT; ++i) {
        v = riceini_get(ini, k_metric[i].section, k_metric[i].key);
        if (v && *v) {
            apply_one_metric(d, v, i, file);
        }
    }
    v = riceini_get(ini, "Typography", "General");
    if (v && *v) {
        char *c = dup_str(v);
        if (c) {
            free(d->font);
            d->font = c;
        }
    }
    for (i = 0; i < FAMILIES; ++i) {
        apply_family(d, ini, i, file);
    }
    report_unknown(d, ini, file, 1);
}

void ricedes_apply_config(ricedes_t *d, const riceini_t *cfg, const char *file)
{
    int i;
    if (!d || !cfg)
        return;
    for (i = 0; i < FAMILIES; ++i)
        apply_family(d, cfg, i, file);
    report_unknown(d, cfg, file, 0);
}

/* ---------------------------------------------------------------- load */

typedef struct {
    char *path;
    riceini_t *ini;
} layer_t;

static char *find_design(const char *name, const char *const *dirs)
{
    char path[PATHLEN];
    size_t i;
    if (!*name || strchr(name, '/') || strstr(name, ".."))
        return NULL;
    for (i = 0; dirs && dirs[i]; ++i) {
        FILE *f;
        if (snprintf(path, sizeof path, "%s/%s.ini", dirs[i], name) >= (int)sizeof path)
            continue;
        f = fopen(path, "r");
        if (f) {
            (void)fclose(f);
            return dup_str(path);
        }
    }
    return NULL;
}

/* Appends the layer for file cur (owned, freed here) to the chain. Returns 0 and says why when
 * the file cannot be read, the chain loops, or it is deeper than MAX_CHAIN. */
static int push_layer(ricedes_t *d, layer_t *layers, size_t *n, char *cur)
{
    char *real = realpath(cur, NULL);
    size_t i;
    int ok = 1;
    if (!real) {
        say(d, RICEDES_D_PROBLEMS, "design file %s cannot be read (no design applied)", cur);
        ok = 0;
    }
    for (i = 0; ok && i < *n; ++i) {
        if (strcmp(layers[i].path, real) == 0) {
            say(d,
                RICEDES_D_PROBLEMS,
                "design chain loops back to %s (no design applied)",
                base_name(real));
            ok = 0;
        }
    }
    if (ok && *n == MAX_CHAIN) {
        say(d, RICEDES_D_PROBLEMS, "design chain is deeper than %d (no design applied)", MAX_CHAIN);
        ok = 0;
    }
    if (ok) {
        layers[*n].path = real;
        layers[*n].ini = riceini_load(cur);
        ok = layers[*n].ini != NULL;
        (*n)++;
    } else {
        free(real);
    }
    free(cur);
    return ok;
}

/* Walks start and its Inherits parents, child first. */
static int
collect_chain(ricedes_t *d, char *cur, const char *const *dirs, layer_t *layers, size_t *n)
{
    while (cur) {
        const char *parent;
        if (!push_layer(d, layers, n, cur)) {
            return 0;
        }
        cur = NULL;
        parent = riceini_get(layers[*n - 1].ini, "Design", "Inherits");
        if (parent && *parent) {
            cur = find_design(parent, dirs);
            if (!cur) {
                say(d,
                    RICEDES_D_PROBLEMS,
                    "%s: [Design] Inherits: \"%s\" not found (no design applied)",
                    base_name(layers[*n - 1].path),
                    parent);
                return 0;
            }
        }
    }
    return 1;
}

/* Applies the chain parents first and records the child as the design in use. */
static void apply_chain(ricedes_t *d, const layer_t *layers, size_t n)
{
    size_t i;
    const char *nm;
    for (i = n; i-- > 0;) {
        char line[PATHLEN + 128];
        nm = riceini_get(layers[i].ini, "Design", "Name");
        apply_design_file(d, layers[i].ini, layers[i].path);
        (void)snprintf(line,
                       sizeof line,
                       "%s (%s)",
                       nm && *nm ? nm : base_name(layers[i].path),
                       base_name(layers[i].path));
        add_unique(&d->chain, line);
    }
    nm = riceini_get(layers[0].ini, "Design", "Name");
    free(d->name);
    free(d->path);
    d->name = dup_str(nm && *nm ? nm : base_name(layers[0].path));
    d->path = dup_str(layers[0].path);
}

int ricedes_load(ricedes_t *d, const char *start, int is_path, const char *const *dirs)
{
    layer_t layers[MAX_CHAIN];
    size_t n = 0, i;
    char *first;
    int ok;
    if (!d || !start || !*start) {
        return 0;
    }
    first = is_path ? dup_str(start) : find_design(start, dirs);
    if (!first) {
        say(d,
            RICEDES_D_PROBLEMS,
            "design \"%s\": not found in the search path (no design applied)",
            start);
        return 0;
    }
    ok = collect_chain(d, first, dirs, layers, &n);
    if (ok && n > 0) {
        apply_chain(d, layers, n);
    }
    for (i = 0; i < n; ++i) {
        free(layers[i].path);
        riceini_free(layers[i].ini);
    }
    return ok && n > 0;
}

/* ---------------------------------------------------------------- object */

ricedes_t *ricedes_new(void)
{
    ricedes_t *d = calloc(1, sizeof *d);
    int i;
    if (!d)
        return NULL;
    d->dump = calloc(1, sizeof *d->dump);
    if (!d->dump) {
        free(d);
        return NULL;
    }
    for (i = 0; i < SLOTS; ++i) {
        d->slot[i].set = 1;
        d->slot[i].v = k_slot_default[i];
    }
    return d;
}

void ricedes_free(ricedes_t *d)
{
    int i;
    if (!d)
        return;
    free(d->name);
    free(d->path);
    free(d->font);
    list_clear(&d->chain);
    for (i = 0; i < RICEDES_D_COUNT; ++i)
        list_clear(&d->diag[i]);
    list_clear(d->dump);
    free(d->dump);
    free(d);
}

const char *ricedes_name(const ricedes_t *d)
{
    return d ? d->name : NULL;
}
const char *ricedes_path(const ricedes_t *d)
{
    return d ? d->path : NULL;
}
ricedes_preset_t ricedes_preset(const ricedes_t *d)
{
    return d && d->name ? d->preset : RICEDES_PRESET_NONE;
}
size_t ricedes_chain_count(const ricedes_t *d)
{
    return d ? d->chain.n : 0;
}
const char *ricedes_chain_at(const ricedes_t *d, size_t i)
{
    return d && i < d->chain.n ? d->chain.v[i] : NULL;
}
int ricedes_metric(const ricedes_t *d, ricedes_metric_t m, int *out)
{
    if (!d || (unsigned)m >= RICEDES_METRIC_COUNT || !d->metric_set[m])
        return 0;
    *out = d->metric[m];
    return 1;
}
const char *ricedes_font(const ricedes_t *d)
{
    return d ? d->font : NULL;
}
double ricedes_slot(const ricedes_t *d, int slot)
{
    return d && slot >= 0 && slot < SLOTS ? d->slot[slot].v : 0;
}
size_t ricedes_diag_count(const ricedes_t *d, ricedes_diag_t kind)
{
    return d && (unsigned)kind < RICEDES_D_COUNT ? d->diag[kind].n : 0;
}
const char *ricedes_diag_at(const ricedes_t *d, ricedes_diag_t kind, size_t i)
{
    return d && (unsigned)kind < RICEDES_D_COUNT && i < d->diag[kind].n ? d->diag[kind].v[i] : NULL;
}

/* ---------------------------------------------------------------- resolve */

static int pill_family(int f)
{
    return k_family_slot[f] < 0 || f == RICEDES_BUTTON || f == RICEDES_INPUT || f == RICEDES_TAB;
}

static len_t base_len(const ricedes_t *d, int f, double legacy)
{
    len_t l = {1, 0, 0};
    if (d->fam[f].radius.set)
        return d->fam[f].radius;
    if (legacy >= 0 || !d->name) {
        l.v = legacy >= 0 ? legacy : 0;
        return l;
    }
    if (k_family_slot[f] < 0) {
        l.full = 1;
        return l;
    }
    return d->slot[k_family_slot[f]];
}

static int any_corner(const family_t *sp)
{
    int c;
    for (c = 0; c < 4; ++c) {
        if (sp->corner[c].tr != RICEDES_TR_UNSET) {
            return 1;
        }
    }
    return 0;
}

static ricedes_treatment_t preset_treatment(ricedes_preset_t pre, int f)
{
    switch (pre) {
    case RICEDES_PRESET_SHARP:
        return RICEDES_TR_SHARP;
    case RICEDES_PRESET_CHAMFERED:
        return RICEDES_TR_CHAMFERED;
    case RICEDES_PRESET_CUT:
        return RICEDES_TR_CUT;
    case RICEDES_PRESET_CAPSULE:
        return pill_family(f) ? RICEDES_TR_CAPSULE : RICEDES_TR_ROUNDED;
    default:
        return RICEDES_TR_ROUNDED;
    }
}

/* The treatment of the whole family: its own block, else a block that names only a size, else
 * the config's legacy radius, else the design's preset. */
static ricedes_treatment_t
family_treatment(const family_t *sp, ricedes_preset_t pre, int f, int legacy)
{
    if (sp->shape != RICEDES_TR_UNSET) {
        return sp->shape;
    }
    if (sp->chamfer.set) {
        return RICEDES_TR_CHAMFERED;
    }
    if (sp->cut.set) {
        return RICEDES_TR_CUT;
    }
    if (sp->radius.set || legacy) {
        return RICEDES_TR_ROUNDED; /* the config's own radius beats the preset */
    }
    return preset_treatment(pre, f);
}

static void resolve_corner(const family_t *sp,
                           ricedes_preset_t pre,
                           int c,
                           double side,
                           int alternate,
                           ricedes_treatment_t *t,
                           double *size)
{
    if (*t == RICEDES_TR_CHAMFERED && sp->chamfer.set) {
        *size = sp->chamfer.v;
    }
    if (*t == RICEDES_TR_CUT && sp->cut.set) {
        *size = sp->cut.v;
    }
    if (alternate && (c == 1 || c == 3)) {
        *t = RICEDES_TR_SHARP;
    }
    if (sp->corner[c].tr != RICEDES_TR_UNSET) {
        *t = sp->corner[c].tr;
        *size = sp->corner[c].len.set ? sp->corner[c].len.v : *size;
    }
    if (pre == RICEDES_PRESET_ADAPTIVE && side > 0 && *t == RICEDES_TR_ROUNDED && !sp->radius.set) {
        *size = fmin(*size, side / 3.0);
    }
    if (*t == RICEDES_TR_SHARP || *t == RICEDES_TR_CAPSULE) {
        *size = 0;
    }
}

void ricedes_resolve(const ricedes_t *d,
                     ricedes_family_t fam,
                     double legacy_radius,
                     double w,
                     double h,
                     ricedes_corners_t *out)
{
    int f = (int)fam, c;
    const family_t *sp;
    len_t base;
    ricedes_preset_t pre;
    ricedes_treatment_t tr;
    int has_corner, asym;
    double side = h > 0 ? h : w;
    memset(out, 0, sizeof *out);
    if (!d || f < 0 || f >= FAMILIES) {
        return;
    }
    if (w > 0 && h > 0) {
        side = fmin(w, h);
    }
    sp = &d->fam[f];
    base = base_len(d, f, legacy_radius);
    pre = d->name ? d->preset : RICEDES_PRESET_NONE;
    has_corner = any_corner(sp);
    asym = sp->asymmetric || (pre == RICEDES_PRESET_ASYMMETRIC && !has_corner);
    tr = family_treatment(sp, pre, f, legacy_radius >= 0);
    if (base.full && tr == RICEDES_TR_ROUNDED) {
        tr = RICEDES_TR_CAPSULE;
    }
    for (c = 0; c < 4; ++c) {
        ricedes_treatment_t t = tr;
        double size = base.v;
        resolve_corner(sp, pre, c, side, asym && !has_corner, &t, &size);
        out->treatment[c] = t;
        out->size[c] = size;
    }
}

/* ---------------------------------------------------------------- dump */

static void dump_line(strlist *l, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    add_unique(l, buf);
}

static void build_dump(const ricedes_t *d)
{
    strlist *l = d->dump;
    size_t i;
    int f, c;
    list_clear(l);
    dump_line(l, "design.name=%s", d->name ? d->name : "(none)");
    dump_line(l, "design.family=%s", ricedes_preset_name(ricedes_preset(d)));
    for (i = 0; i < d->chain.n; ++i)
        dump_line(l, "design.chain.%u=%s", (unsigned)i, d->chain.v[i]);
    for (i = 0; i < SLOTS; ++i)
        dump_line(l, "radius.%s=%g", k_slot[i], d->slot[i].v);
    for (i = 0; i < RICEDES_METRIC_COUNT; ++i)
        if (d->metric_set[i])
            dump_line(l, "metric.%s.%s=%d", k_metric[i].section, k_metric[i].key, d->metric[i]);
    if (d->font)
        dump_line(l, "typography.general=%s", d->font);
    for (f = 0; f < FAMILIES; ++f) {
        ricedes_corners_t o;
        ricedes_resolve(d, (ricedes_family_t)f, -1, 0, 0, &o);
        for (c = 0; c < 4; ++c)
            dump_line(l,
                      "asks.%s.%s=%s %g",
                      k_family[f],
                      k_corner_key[c],
                      k_treatment[o.treatment[c]],
                      o.size[c]);
    }
}

size_t ricedes_dump_count(const ricedes_t *d)
{
    if (!d)
        return 0;
    build_dump(d);
    return d->dump->n;
}
const char *ricedes_dump_at(const ricedes_t *d, size_t i)
{
    return d && i < d->dump->n ? d->dump->v[i] : NULL;
}
