# SPDX-License-Identifier: MIT
qt6_test_dep = dependency('qt6', modules : ['Core', 'Test'], include_type : 'system')

foreach name : ['activity', 'bottleneck', 'configlines', 'cpusensors', 'ema', 'frameclients', 'framering', 'gpuchannel', 'gpudevices', 'gpuinfo', 'gpuquantity', 'hwmon', 'intelgpu', 'labelmode', 'memstats', 'nvml', 'pcilink', 'pressure', 'proccounters', 'seriesstore', 'settingsundo', 'statusfit', 'systemfans', 'threadcpu', 'timeaxis']
  src = files('test_@0@.cpp'.format(name))
  test(name,
    executable('test_' + name,
      src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
      dependencies : [qt6_test_dep, core_dep]))
endforeach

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
