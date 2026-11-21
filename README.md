# rice-design

Design profiles for the rice theming engines: a shared reader for the *shape* of a
control, so that the GTK 2/3/4 and Qt 4/5/6 engines read one file format and agree on
what it means. Pure C99 on top of rice-ini. Meson build, pkg-config file, shared library
by default; it can also be built static, exporting nothing.

A design says how each of 21 component families is shaped (button, input, menu, tab,
row, check, scrollbar, focus ring, ...): which corner treatment, how big, plus a few
metrics and a font. It says nothing about colour. Colour belongs to the palette.

## Design file

systemd-style INI, read with rice-ini. Names are case sensitive.

    [Design]
    Name=soft
    Schema=1
    Family=rounded
    Inherits=base

    [Radius]
    md=9

    [Border]
    Width=1

    [Metrics]
    Spacing=6

    [Typography]
    General=Inter 10

    [Shape.button]
    Radius=8px

    [Shape.tab]
    Shape=capsule

`Family` is the preset: `sharp`, `rounded`, `chamfered`, `cut`, `asymmetric`, `capsule`
or `adaptive`. `Inherits` is optional; parents load first and the chain is at most 8
deep. `[Radius]` is the scale `none xs sm md lg xl xxl`, in px. `[Metrics]` takes
`Spacing`, `Padding`, `ControlHeight`, `ScrollBarWidth`, `IndicatorSize`, `FocusWidth`
and `FocusOffset`. Each `[Shape.<family>]` block overrides the preset for one family.

Treatments: `sharp`, `rounded`, `chamfered`, `cut`, `capsule`. A family block takes
`Shape` (a treatment, or `asymmetric` for a different treatment per corner), `Radius`,
`Chamfer`, `Cut` and the per-corner `TopLeft`, `TopRight`, `BottomRight`, `BottomLeft`
(CSS order). Lengths outside 0..200 px are clamped and
reported. Unknown keys are reported with the file they came from; one typo never rejects
a design.

## Use

    ricedes_t *d = ricedes_new();
    const char *dirs[] = {"/home/me/.config/rice/designs", "/usr/share/rice-gtk3/designs", NULL};
    ricedes_load(d, "soft", 0, dirs);          /* a name, or a path with is_path = 1 */
    ricedes_apply_config(d, cfg, "gtk3.conf"); /* the engine config's [Shape.<family>] blocks */

    ricedes_corners_t c;
    ricedes_resolve(d, RICEDES_BUTTON, legacy_radius, w, h, &c);
    /* c.treatment[4] and c.size[4], corners in CSS order: TL TR BR BL */

    int px;
    if (ricedes_metric(d, RICEDES_M_SPACING, &px)) { ... }
    ricedes_free(d);

Resolution order for one family: its `[Shape.<family>]` block, then the engine's own
`[Shape] Radius` (`legacy_radius`, pass a negative number when unset), then the preset,
then the radius scale. The adaptive preset is the only one that reads `w` and `h`.
A capsule has size 0; the engine computes min(w, h) / 2 at draw time.

Problems, unknown keys and clamps are listed per kind with `ricedes_diag_count` and
`ricedes_diag_at`. `ricedes_dump_count` and `ricedes_dump_at` give the design as sorted
`key=value` lines so two engines can be diffed.

What a toolkit cannot draw is the engine's business, not this library's: an engine
rounds or downgrades the treatment and reports it.

## Notes

- The header compiles as C++11 (checked with
  `g++ -std=c++11 -Wall -Wextra -Werror -pedantic`; rice-ini's include directory must be on
  the path, since the header includes `rice-ini/rice-ini.h`).
- The 21 `RICEDES_API` functions in the header are exactly the 21 symbols the shared
  library exports (compared against `nm -D`).

## Licence

GPL-3.0-or-later (`LICENSE`). No third-party code; see `NOTICE` and `CREDITS.md`.

## Build

    make build
    make check          # format-check, test, lint (clang-tidy), shellcheck
    make install        # PREFIX defaults to ~/.local
    make compdb         # compile_commands.json for clangd, via bear
