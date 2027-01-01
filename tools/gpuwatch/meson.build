# SPDX-License-Identifier: MIT
project('gpuwatch', 'cpp',
  version : '0.1.0',
  license : 'MIT AND BSD-2-Clause',
  meson_version : '>= 0.63',
  default_options : ['cpp_std=c++17', 'warning_level=3', 'buildtype=debugoptimized', 'b_ndebug=if-release'])

subdir('layer')

# Without the application: e.g. a 32-bit build of the layer only (see
# cross/).
if not get_option('app')
  subdir_done()
endif

qt6 = import('qt6')
qt6_dep = dependency('qt6', modules : ['Core', 'DBus', 'Gui', 'Widgets'], include_type : 'system')
# NVML is loaded with dlopen at run time; no build dependency on the driver.
dl_dep = dependency('dl')
# PipeWire's profiler for the Audio page; without it there is none.
pipewire_dep = dependency('libpipewire-0.3', required : get_option('pipewire'), include_type : 'system')
core_sources = []
if pipewire_dep.found()
  core_sources += files('src/pipewiresource.cpp', 'src/pwprofiler.cpp')
  pipewire_dep = declare_dependency(compile_args : '-DGPUWATCH_PIPEWIRE', dependencies : pipewire_dep)
endif

# The outputs' refresh rate and VRR state; without it they stay unknown.
libdrm_dep = dependency('libdrm', required : get_option('libdrm'), include_type : 'system')
if libdrm_dep.found()
  libdrm_dep = declare_dependency(compile_args : '-DGPUWATCH_LIBDRM', dependencies : libdrm_dep)
endif

# Qt Core only for reading data files (the Optimize page's catalog).
qt6_core_dep = dependency('qt6', modules : ['Core'], include_type : 'system')

# Everything that does not need a window, so the tests can link it.
core_lib = static_library('gpuwatch-core',
  core_sources + files('src/activity.cpp', 'src/audiochannel.cpp', 'src/audioprofile.cpp', 'src/amdgpu.cpp', 'src/autopick.cpp', 'src/amdgpumetrics.cpp', 'src/bandfill.cpp', 'src/bottleneck.cpp', 'src/catalog.cpp', 'src/clocksource.cpp', 'src/configlines.cpp', 'src/cooling.cpp', 'src/coolingchannel.cpp', 'src/cpuchannel.cpp', 'src/cpusensors.cpp', 'src/displayoutputs.cpp', 'src/drivercounters.cpp', 'src/drmclients.cpp', 'src/efficiency.cpp', 'src/ema.cpp', 'src/fanchannel.cpp', 'src/frameclients.cpp',
        'src/framerecorder.cpp', 'src/framering.cpp', 'src/gpuchannel.cpp', 'src/gpudevices.cpp', 'src/gridcolumns.cpp', 'src/gpuinfo.cpp', 'src/gpuquantity.cpp', 'src/hwmon.cpp', 'src/intelgpu.cpp', 'src/labelmode.cpp', 'src/memorychannel.cpp', 'src/memstats.cpp', 'src/pagerefresh.cpp',
        'src/nvml.cpp', 'src/optimize.cpp', 'src/optimizetext.cpp', 'src/pcilink.cpp', 'src/pressure.cpp', 'src/proccounters.cpp', 'src/recorder.cpp',
        'src/seriesstore.cpp', 'src/settingsundo.cpp', 'src/statusfit.cpp', 'src/systemfans.cpp', 'src/thermalresistance.cpp', 'src/threadcpu.cpp', 'src/timeaxis.cpp', 'src/timerange.cpp', 'src/trend.cpp', 'src/valuescale.cpp', 'src/videoranking.cpp', 'src/vidmemchannel.cpp', 'src/vidmemmap.cpp', 'src/wallclock.cpp', 'src/windowplacement.cpp'),
  include_directories : include_directories('layer'),
  dependencies : [dl_dep, pipewire_dep, libdrm_dep, qt6_core_dep])
core_dep = declare_dependency(link_with : core_lib, dependencies : [dl_dep, pipewire_dep, libdrm_dep, qt6_core_dep],
  include_directories : include_directories('src', 'layer'))

moc = qt6.compile_moc(headers : files('src/chartwidget.h', 'src/gpuview.h', 'src/mainwindow.h', 'src/nvmlworker.h',
                                      'src/sensorcard.h', 'src/windowgeometry.h', 'src/windowoutputs.h'),
                      dependencies : qt6_dep)

resources = qt6.compile_resources(sources : files('data/gpuwatch.qrc'))

executable('gpuwatch',
  files('src/accentstyle.cpp', 'src/chartwidget.cpp', 'src/coolingsettings.cpp', 'src/coolingview.cpp', 'src/crosshair.cpp', 'src/detailview.cpp',
        'src/emblembutton.cpp', 'src/fieldfocus.cpp', 'src/keepabove.cpp', 'src/kwinscript.cpp',
        'src/headerbadges.cpp', 'src/kpitiles.cpp', 'src/main.cpp',
        'src/gpuview.cpp', 'src/mainwindow.cpp', 'src/processtable.cpp', 'src/rangewindow.cpp',
        'src/nvmlworker.cpp', 'src/screenshot.cpp', 'src/sensorcard.cpp', 'src/settingspage.cpp', 'src/vidmemview.cpp',
        'src/pageorder.cpp', 'src/sidebar.cpp', 'src/sizehistogram.cpp',
        'src/statestrip.cpp', 'src/statusleds.cpp', 'src/theme.cpp', 'src/tintedicon.cpp', 'src/windowframe.cpp',
        'src/windowgeometry.cpp', 'src/windowoutputs.cpp'),
  moc, resources,
  dependencies : [qt6_dep, core_dep],
  cpp_args : ['-DGPUWATCH_VERSION="@0@"'.format(meson.project_version())],
  install : true)

install_data('data/gpuwatch.svg',
  install_dir : get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps')
# The absolute path: ~/.local/bin is often not in the PATH of the
# desktop session, which then finds the entry but cannot start it.
desktop_conf = configuration_data()
desktop_conf.set('BINDIR', get_option('prefix') / get_option('bindir'))
configure_file(input : 'data/gpuwatch.desktop.in', output : 'gpuwatch.desktop',
  configuration : desktop_conf, install_dir : get_option('datadir') / 'applications')

# Optional: the CPU package power needs read access to the RAPL energy
# counter, root only by default (see the README).
if get_option('install_udev_rules')
  udev_dep = dependency('udev', required : false)
  udev_dir = udev_dep.found() ? udev_dep.get_variable(pkgconfig : 'udevdir') : get_option('prefix') / 'lib' / 'udev'
  rule_conf = configuration_data()
  rule_conf.set('GROUP', get_option('rapl_group'))
  rule_conf.set('CHGRP', find_program('chgrp').full_path())
  rule_conf.set('CHMOD', find_program('chmod').full_path())
  configure_file(input : 'data/60-gpuwatch-rapl.rules.in', output : '60-gpuwatch-rapl.rules',
    configuration : rule_conf, install_dir : udev_dir / 'rules.d')
endif

if get_option('tests')
  subdir('tests')
endif
