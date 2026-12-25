# SPDX-License-Identifier: MIT
# Build of the imported vashim sources (see README.md). The flags follow the
# build commands of the source archive.
project('vashim', 'c',
  version : '2026-12-05',
  license : 'MIT',
  meson_version : '>= 0.63',
  default_options : ['c_std=c11', 'buildtype=release', 'warning_level=1'])

if host_machine.cpu_family() != 'x86_64'
  error('vashim forwards system calls with the x86-64 syscall instruction; other architectures are not supported')
endif

threads_dep = dependency('threads')
shim_args = ['-fvisibility=hidden']

# The LD_PRELOAD library, and the diagnostic build that also logs the call
# sites of the NVIDIA ioctls.
shared_module('ndx12vashim', 'vashim.c', 'vashim-core.c',
  name_prefix : 'lib',
  c_args : shim_args,
  dependencies : threads_dep)
shared_module('ndx12vashim-sites', 'vashim.c', 'vashim-core.c',
  name_prefix : 'lib',
  c_args : shim_args + ['-DVASHIM_SITES'],
  dependencies : threads_dep)

# Offline tools for traces of trace-rm-map.bt and shim logs.
executable('va-collide', 'va-collide.c')
executable('vashim-replay', 'vashim-replay.c', 'vashim-core.c')
executable('vashim-check', 'vashim-check.c')

# Tests. With -DVASHIM_TEST the NVIDIA requests go to a model of RM in
# test-vashim.c instead of the kernel, so no GPU or driver is needed. Each
# test writes its logs into its own directory in the build tree.
test_logs = meson.current_build_dir() / 'test-logs'
foreach d : ['linked', 'sites-plt', 'sites-mem']
  run_command('mkdir', '-p', test_logs / d, check : true)
endforeach

# 1: the shim linked into the test program
test_linked = executable('test-vashim', 'test-vashim.c', 'vashim.c', 'vashim-core.c',
  c_args : ['-DVASHIM_TEST'],
  dependencies : threads_dep)
test('linked', test_linked, args : [test_logs / 'linked'])

# 2 and 3: the diagnostic build as a shared library, called through the PLT
# and through a memory slot (-fno-plt)
sitestest_lib = shared_library('vashim-sitestest', 'vashim.c', 'vashim-core.c',
  c_args : shim_args + ['-DVASHIM_TEST', '-DVASHIM_SITES'],
  # vashim_test_raw(), the model of RM, comes from the test program.
  link_args : ['-Wl,-z,undefs'],
  dependencies : threads_dep)
test_plt = executable('test-vashim-sites-plt', 'test-vashim.c',
  c_args : ['-DVASHIM_SITES'],
  link_with : sitestest_lib,
  export_dynamic : true,
  dependencies : threads_dep)
test('sites-plt', test_plt, args : [test_logs / 'sites-plt'])
test_mem = executable('test-vashim-sites-mem', 'test-vashim.c',
  c_args : ['-fno-plt', '-DVASHIM_SITES', '-DEXPECT_HOW="mem"'],
  link_with : sitestest_lib,
  export_dynamic : true,
  dependencies : threads_dep)
test('sites-mem', test_mem, args : [test_logs / 'sites-mem'])

# 4: the decision core's rule for normalized shifted unmaps, at its boundaries
test('core', executable('test-core', 'test-core.c', 'vashim-core.c'))
