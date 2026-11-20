/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <rice-design/rice-design.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c);                  \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static char dir[] = "/tmp/ricedes-XXXXXX";

static void put(const char *name, const char *text)
{
    char p[256];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s.ini", dir, name);
    f = fopen(p, "w");
    if (!f)
        exit(2);
    fputs(text, f);
    fclose(f);
}

static ricedes_corners_t
ask(const ricedes_t *d, ricedes_family_t f, double legacy, double w, double h)
{
    ricedes_corners_t c;
    ricedes_resolve(d, f, legacy, w, h, &c);
    return c;
}

static int has(const ricedes_t *d, ricedes_diag_t k, const char *needle)
{
    size_t i;
    for (i = 0; i < ricedes_diag_count(d, k); ++i)
        if (strstr(ricedes_diag_at(d, k, i), needle))
            return 1;
    return 0;
}

int main(void)
{
    const char *dirs[2];
    ricedes_t *d;
    ricedes_corners_t c;
    int m;
    if (!mkdtemp(dir))
        return 2;
    dirs[0] = dir;
    dirs[1] = NULL;
    put("sharp", "[Design]\nName=Sharp\nFamily=sharp\n");
    put("child",
        "[Design]\nInherits=sharp\nName=Child\n[Metrics]\nSpacing=4\nPadding=500\n"
        "[Shape.button]\nShape=chamfered\nChamfer=4px\n"
        "[Shape.popover]\nTopLeft=rounded 6\nBottomRight=cut 6\n[Bogus]\nx=1\n");
    put("loopa", "[Design]\nInherits=loopb\n");
    put("loopb", "[Design]\nInherits=loopa\n");
    put("orphan", "[Design]\nInherits=nothere\n");
    put("sized",
        "[Design]\nFamily=sharp\n[Shape.button]\nRadius=7px\n[Shape.tab]\nShape=capsule\n");
    put("scale",
        "[Design]\nFamily=adaptive\n[Radius]\nmd=9.5\nlg=-3\n[Shape.input]\nRadius=full\n");

    /* no design: the engine owns the built-in look, so an unset radius asks for 0 */
    d = ricedes_new();
    c = ask(d, RICEDES_BUTTON, -1, 0, 0);
    CHECK(c.size[0] == 0);
    c = ask(d, RICEDES_BUTTON, 6, 0, 0);
    CHECK(c.size[0] == 6);
    CHECK(ricedes_name(d) == NULL);
    ricedes_free(d);

    /* chain: parent first, child overrides, clamp and unknown reported */
    d = ricedes_new();
    CHECK(ricedes_load(d, "child", 0, dirs) == 1);
    CHECK(ricedes_chain_count(d) == 2);
    CHECK(strncmp(ricedes_chain_at(d, 0), "Sharp", 5) == 0);
    CHECK(ricedes_metric(d, RICEDES_M_SPACING, &m) && m == 4);
    CHECK(ricedes_metric(d, RICEDES_M_PADDING, &m) && m == 64);
    CHECK(has(d, RICEDES_D_CLAMPS, "Padding"));
    CHECK(has(d, RICEDES_D_UNKNOWN, "[Bogus] x"));
    c = ask(d, RICEDES_WINDOW, -1, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_SHARP);
    c = ask(d, RICEDES_BUTTON, -1, 0, 0);
    CHECK(c.treatment[2] == RICEDES_TR_CHAMFERED && c.size[2] == 4);
    c = ask(d, RICEDES_POPOVER, -1, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_ROUNDED && c.size[0] == 6);
    CHECK(c.treatment[2] == RICEDES_TR_CUT && c.size[2] == 6);
    ricedes_free(d);

    /* broken chains apply nothing */
    d = ricedes_new();
    CHECK(ricedes_load(d, "loopa", 0, dirs) == 0 && ricedes_name(d) == NULL);
    CHECK(has(d, RICEDES_D_PROBLEMS, "loops"));
    ricedes_free(d);
    d = ricedes_new();
    CHECK(ricedes_load(d, "orphan", 0, dirs) == 0 && has(d, RICEDES_D_PROBLEMS, "nothere"));
    ricedes_free(d);
    d = ricedes_new();
    CHECK(ricedes_load(d, "../etc", 0, dirs) == 0);
    ricedes_free(d);

    /* a family block that names a size beats the preset; the legacy radius beats both */
    d = ricedes_new();
    CHECK(ricedes_load(d, "sized", 0, dirs) == 1);
    c = ask(d, RICEDES_BUTTON, -1, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_ROUNDED && c.size[0] == 7);
    c = ask(d, RICEDES_TAB, -1, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_CAPSULE);
    c = ask(d, RICEDES_MENU, 5, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_ROUNDED && c.size[0] == 5);
    c = ask(d, RICEDES_MENU, -1, 0, 0);
    CHECK(c.treatment[0] == RICEDES_TR_SHARP);
    ricedes_free(d);

    /* scale: fractions kept, negatives clamped, full is a capsule, adaptive bounds by the box */
    d = ricedes_new();
    CHECK(ricedes_load(d, "scale", 0, dirs) == 1);
    CHECK(ricedes_slot(d, 3) == 9.5 && ricedes_slot(d, 4) == 0);
    CHECK(has(d, RICEDES_D_CLAMPS, "lg"));
    c = ask(d, RICEDES_INPUT, -1, 100, 30);
    CHECK(c.treatment[0] == RICEDES_TR_CAPSULE);
    c = ask(d, RICEDES_MENU, -1, 60, 12);
    CHECK(c.treatment[0] == RICEDES_TR_ROUNDED && c.size[0] == 4);
    c = ask(d, RICEDES_ROW, -1, 60, 6);
    CHECK(c.size[0] == 2);
    ricedes_free(d);

    /* determinism */
    {
        ricedes_t *a = ricedes_new(), *b = ricedes_new();
        size_t i;
        ricedes_load(a, "child", 0, dirs);
        ricedes_load(b, "child", 0, dirs);
        CHECK(ricedes_dump_count(a) == ricedes_dump_count(b) && ricedes_dump_count(a) > 20);
        for (i = 0; i < ricedes_dump_count(a); ++i)
            CHECK(strcmp(ricedes_dump_at(a, i), ricedes_dump_at(b, i)) == 0);
        ricedes_free(a);
        ricedes_free(b);
    }
    {
        char cmd[300];
        snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
        if (system(cmd) != 0)
            fails++;
    }
    return fails ? 1 : 0;
}
