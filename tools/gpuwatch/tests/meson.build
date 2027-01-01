# SPDX-License-Identifier: MIT
qt6_test_dep = dependency('qt6', modules : ['Core', 'Test'], include_type : 'system')

foreach name : ['activity', 'audiochannel', 'amdgpu', 'amdgpumetrics', 'autopick', 'bandfill', 'bottleneck', 'clocksource', 'configlines', 'cooling', 'cpuchannel', 'cpusensors', 'displayoutputs', 'drivercounters', 'drmclients', 'efficiency', 'ema', 'fanchannel', 'frameclients', 'framerecorder', 'framering', 'gpuchannel', 'gpudevices', 'gpuinfo', 'gpuquantity', 'gridcolumns', 'hwmon', 'intelgpu', 'labelmode', 'memorychannel', 'memstats', 'optimize', 'pagerefresh', 'pcilink', 'pressure', 'proccounters', 'recorder', 'seriesstore', 'settingsundo', 'statusfit', 'systemfans', 'thermalresistance', 'threadcpu', 'timeaxis', 'timerange', 'trend', 'valuescale', 'videoranking', 'vidmemchannel', 'vidmemmap', 'wallclock']
  src = files('test_@0@.cpp'.format(name))
  test(name,
    executable('test_' + name,
      src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
      dependencies : [qt6_test_dep, core_dep]))
endforeach

# PipeWire's profiler events, built by hand as module-profiler writes
# them; needs PipeWire's headers, not a running PipeWire.
if pipewire_dep.found()
  src = files('test_pwprofiler.cpp')
  test('pwprofiler',
    executable('test_pwprofiler',
      src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
      dependencies : [qt6_test_dep, core_dep]))
endif

# The catalog of the Optimize page, the file the resource is built from.
src = files('test_catalog.cpp')
test('catalog',
  executable('test_catalog',
    src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    cpp_args : ['-DCATALOG_FILE="@0@"'.format(meson.project_source_root() / 'data' / 'optimize-catalog.json')],
    dependencies : [qt6_test_dep, core_dep]))
src = files('test_optimizetext.cpp')
test('optimizetext',
  executable('test_optimizetext',
    src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    cpp_args : ['-DCATALOG_FILE="@0@"'.format(meson.project_source_root() / 'data' / 'optimize-catalog.json')],
    dependencies : [qt6_test_dep, core_dep]))

# The KWin script also runs in node against a stand-in for KWin's API,
# where node is installed.
node = find_program('node', 'nodejs', required : false)
src = files('test_windowplacement.cpp')
test('windowplacement',
  executable('test_windowplacement',
    src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    dependencies : [qt6_test_dep, core_dep]),
  env : node.found() ? ['NODE=' + node.full_path()] : [])

# NVML against a fake library with two GPUs, loaded with dlopen as the
# real one.
fake_nvml = shared_module('fakenvml', files('fakenvml.cpp'),
  gnu_symbol_visibility : 'hidden')
src = files('test_nvml.cpp')
test('nvml',
  executable('test_nvml',
    src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    cpp_args : ['-DFAKE_NVML="@0@"'.format(fake_nvml.full_path())],
    dependencies : [qt6_test_dep, core_dep]),
  depends : fake_nvml)

# The layer's list of programs to leave out.
src = files('test_layerblacklist.cpp')
test('layerblacklist',
  executable('test_layerblacklist',
    src, '../layer/blacklist.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    include_directories : include_directories('../layer'),
    dependencies : [qt6_test_dep]))

# The layer's GPU timing against a fake driver, where the Vulkan headers are.
if vulkan_dep.found()
  src = files('test_gputiming.cpp')
  test('gputiming',
    executable('test_gputiming',
      src, '../layer/gputiming.cpp',
      qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
      include_directories : include_directories('../layer'),
      dependencies : [qt6_test_dep, vulkan_dep.partial_dependency(compile_args : true, includes : true)]))
endif

# The order of the sidebar's pages.
src = files('test_pageorder.cpp')
test('pageorder',
  executable('test_pageorder',
    src, '../src/pageorder.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
    include_directories : include_directories('../src'),
    dependencies : [qt6_test_dep]))

# The sidebar's rows against what its delegate draws, in a window on the
# offscreen platform.
qt6_widgets_test_dep = dependency('qt6', modules : ['Core', 'Gui', 'Widgets', 'Test'], include_type : 'system')
src = files('test_sidebar.cpp')
test('sidebar',
  executable('test_sidebar',
    src, '../src/sidebar.cpp', '../src/theme.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# The colours of the quantities: contrast, no pure red on the dark
# ground, and series that share a chart apart.
src = files('test_theme.cpp')
test('theme',
  executable('test_theme',
    src, '../src/theme.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# Theme icons tinted in our colours, against a small icon theme laid
# out as Breeze's, offscreen.
src = files('test_tintedicon.cpp')
test('tintedicon',
  executable('test_tintedicon',
    src, '../src/tintedicon.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# A process table's alignment, row colours and tints, offscreen.
src = files('test_processtable.cpp')
test('processtable',
  executable('test_processtable',
    src, '../src/processtable.cpp', '../src/theme.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# Where a detail page puts its state strip, offscreen.
src = files('test_detailview.cpp')
test('detailview',
  executable('test_detailview',
    src, '../src/detailview.cpp', '../src/crosshair.cpp', '../src/rangewindow.cpp', '../src/processtable.cpp', '../src/sensorcard.cpp', '../src/chartwidget.cpp', '../src/statestrip.cpp',
    '../src/theme.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    qt6.compile_moc(headers : files('../src/chartwidget.h', '../src/sensorcard.h'), dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# What a state strip shows, offscreen.
src = files('test_statestrip.cpp')
test('statestrip',
  executable('test_statestrip',
    src, '../src/statestrip.cpp', '../src/chartwidget.cpp', '../src/theme.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    qt6.compile_moc(headers : files('../src/chartwidget.h'), dependencies : qt6_widgets_test_dep),
    dependencies : [qt6_widgets_test_dep, core_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])

# A field's focus across a rebuild of its rows, in a scrolling window on
# the offscreen platform.
src = files('test_fieldfocus.cpp')
test('fieldfocus',
  executable('test_fieldfocus',
    src, '../src/fieldfocus.cpp',
    qt6.compile_moc(sources : src, dependencies : qt6_widgets_test_dep),
    include_directories : include_directories('../src'),
    dependencies : [qt6_widgets_test_dep]),
  env : ['QT_QPA_PLATFORM=offscreen'])
