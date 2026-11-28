# SPDX-License-Identifier: MIT
project('gpuwatch', 'cpp',
  version : '0.1.0',
  license : 'MIT',
  meson_version : '>= 0.63',
  default_options : ['cpp_std=c++17', 'warning_level=3', 'buildtype=debugoptimized'])

qt6 = import('qt6')
# NVML is loaded with dlopen at run time; no build dependency on the driver.
dl_dep = dependency('dl')

# Everything that does not need a window, so the tests can link it.
core_lib = static_library('gpuwatch-core',
  files('src/activity.cpp', 'src/ema.cpp', 'src/gpuinfo.cpp', 'src/hwmon.cpp', 'src/labelmode.cpp',
        'src/nvml.cpp', 'src/pcilink.cpp', 'src/proccounters.cpp', 'src/seriesstore.cpp',
        'src/timeaxis.cpp'),
  dependencies : dl_dep)
core_dep = declare_dependency(link_with : core_lib, dependencies : dl_dep,
  include_directories : include_directories('src'))

subdir('tests')
