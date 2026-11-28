# SPDX-License-Identifier: MIT
qt6_test_dep = dependency('qt6', modules : ['Core', 'Test'], include_type : 'system')

foreach name : ['activity', 'bottleneck', 'ema', 'frameclients', 'framering', 'gpuinfo', 'hwmon', 'labelmode', 'nvml', 'pcilink', 'proccounters', 'seriesstore', 'threadcpu', 'timeaxis']
  src = files('test_@0@.cpp'.format(name))
  test(name,
    executable('test_' + name,
      src, qt6.compile_moc(sources : src, dependencies : qt6_test_dep),
      dependencies : [qt6_test_dep, core_dep]))
endforeach
