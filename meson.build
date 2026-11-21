project('rice-design', ['c'],
  version: files('VERSION'),
  license: 'GPL-3.0-or-later',
  meson_version: '>=1.0',
  default_options: ['c_std=c99', 'warning_level=3', 'werror=true'])

ini = dependency('rice-ini')
m = meson.get_compiler('c').find_library('m')
inc = include_directories('include')

if get_option('default_library') == 'static'
  lib_args = ['-DRICEDES_STATIC']
else
  lib_args = ['-DRICEDES_BUILDING']
endif

rice_design = library('rice-design', 'src/design.c',
  include_directories: inc, c_args: lib_args, dependencies: [ini, m],
  version: meson.project_version(), soversion: '0',
  gnu_symbol_visibility: 'hidden', install: true)

install_subdir('include/rice-design', install_dir: get_option('includedir'))

pkg = import('pkgconfig')
pkg.generate(rice_design, name: 'rice-design',
  description: 'Design profiles for the rice theming engines',
  requires: ['rice-ini'], libraries: ['-lm'], subdirs: [])

rice_design_dep = declare_dependency(include_directories: inc, link_with: rice_design,
  dependencies: [ini],
  compile_args: get_option('default_library') == 'static' ? ['-DRICEDES_STATIC'] : [])

if get_option('tests')
  subdir('tests')
endif
