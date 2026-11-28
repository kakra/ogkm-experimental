# SPDX-License-Identifier: MIT
project('gpuwatch', 'cpp',
  version : '0.1.0',
  license : 'MIT',
  meson_version : '>= 0.63',
  default_options : ['cpp_std=c++17', 'warning_level=3', 'buildtype=debugoptimized'])

qt6 = import('qt6')

# Everything that does not need a window, so the tests can link it.
core_lib = static_library('gpuwatch-core',
  files('src/hwmon.cpp', 'src/proccounters.cpp', 'src/seriesstore.cpp', 'src/timeaxis.cpp'))
core_dep = declare_dependency(link_with : core_lib, 
  include_directories : include_directories('src'))

subdir('tests')
