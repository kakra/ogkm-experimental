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
cc = meson.get_compiler('c')
dl_dep = cc.find_library('dl', required : false)
shim_args = ['-fvisibility=hidden']

# The shim library: an LD_PRELOAD library, and with the Vulkan headers also an
# implicit Vulkan layer that patches the GOT slots of the NVIDIA libraries
# instead of replacing ioctl() and syscall() process-wide. Both roles are one
# file, so that loading it both ways gives one instance (see vashim.c).
vulkan_dep = dependency('vulkan', required : get_option('vulkan_layer'))
lib_src = ['vashim.c', 'vashim-core.c']
lib_args = shim_args + ['-DVASHIM_PRELOAD']
lib_deps = [threads_dep, dl_dep]
if vulkan_dep.found()
  lib_src += 'vashim-layer.c'
  lib_args += '-DVASHIM_LAYER'
  lib_deps += vulkan_dep.partial_dependency(compile_args : true, includes : true)
endif
vashim_lib = shared_module('vashim', lib_src,
  name_prefix : 'lib',
  c_args : lib_args,
  dependencies : lib_deps,
  install : true,
  install_dir : get_option('libdir'))
if vulkan_dep.found()
  configure_file(input : 'VkLayer_vashim.json.in',
    output : 'VkLayer_vashim.json',
    configuration : {'library_path' : get_option('prefix') / get_option('libdir') / 'libvashim.so'},
    install_dir : get_option('datadir') / 'vulkan' / 'implicit_layer.d')
endif

# The diagnostic build (LD_PRELOAD only), which also logs the call sites of the
# NVIDIA ioctls.
shared_module('vashim-sites', 'vashim.c', 'vashim-core.c',
  name_prefix : 'lib',
  c_args : shim_args + ['-DVASHIM_SITES'],
  dependencies : [threads_dep, dl_dep])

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
  dependencies : [threads_dep, dl_dep])
test('linked', test_linked, args : [test_logs / 'linked'])

# 2 and 3: the diagnostic build as a shared library, called through the PLT
# and through a memory slot (-fno-plt)
sitestest_lib = shared_library('vashim-sitestest', 'vashim.c', 'vashim-core.c',
  c_args : shim_args + ['-DVASHIM_TEST', '-DVASHIM_SITES'],
  # vashim_test_raw(), the model of RM, comes from the test program.
  link_args : ['-Wl,-z,undefs'],
  dependencies : [threads_dep, dl_dep])
test_plt = executable('test-vashim-sites-plt', 'test-vashim.c',
  c_args : ['-DVASHIM_SITES'],
  link_with : sitestest_lib,
  export_dynamic : true,
  dependencies : [threads_dep, dl_dep])
test('sites-plt', test_plt, args : [test_logs / 'sites-plt'])
test_mem = executable('test-vashim-sites-mem', 'test-vashim.c',
  c_args : ['-fno-plt', '-DVASHIM_SITES', '-DEXPECT_HOW="mem"'],
  link_with : sitestest_lib,
  export_dynamic : true,
  dependencies : [threads_dep, dl_dep])
test('sites-mem', test_mem, args : [test_logs / 'sites-mem'])

# 4: GOT patching of a target lazily bound (and still unresolved), under RELRO
# and built with -fno-plt (GLOB_DAT slots)
run_command('mkdir', '-p', test_logs / 'got', check : true)
test_got = executable('test-got', 'test-got.c', 'vashim.c', 'vashim-core.c',
  c_args : ['-DVASHIM_TEST', '-DVASHIM_LAYER'],
  dependencies : [threads_dep, cc.find_library('dl', required : false)])
foreach v : [['lazy', [], ['-Wl,-z,lazy']], ['now', [], ['-Wl,-z,now', '-Wl,-z,relro']],
             ['noplt', ['-fno-plt'], ['-Wl,-z,lazy']]]
  target = shared_module('got-target-' + v[0], 'test-got-target.c',
    name_prefix : 'lib',
    c_args : v[1],
    link_args : v[2])
  test('got-' + v[0], test_got, args : [target.full_path(), v[0], test_logs / 'got'], depends : target)
endforeach

# 5: one shim per process: the same file loaded twice is one object, a second
# file (copy B) stays passive, and of two copies loaded together (C and D,
# both needed by the pair library) exactly one does
run_command('mkdir', '-p', test_logs / 'instance', check : true)
inst_libs = []
foreach c : ['a', 'b']
  inst_libs += shared_module('vashim-instance-' + c, 'vashim.c', 'vashim-core.c',
    name_prefix : 'lib',
    c_args : shim_args + ['-DVASHIM_PRELOAD'],
    dependencies : [threads_dep, dl_dep])
endforeach
inst_pair_deps = []
foreach c : ['c', 'd']
  inst_pair_deps += shared_library('vashim-instance-' + c, 'vashim.c', 'vashim-core.c', 'test-instance-pair.c',
    c_args : shim_args + ['-DVASHIM_PRELOAD', '-DTAG=' + c],
    dependencies : [threads_dep, dl_dep])
endforeach
inst_pair = shared_module('vashim-instance-pair', 'test-instance-pair.c',
  name_prefix : 'lib',
  link_with : inst_pair_deps)
# and (with the layer build) the library pins itself when it is loaded
inst_args = [inst_libs[0].full_path(), inst_libs[1].full_path(), inst_pair.full_path(), test_logs / 'instance']
inst_dep_targets = inst_libs + [inst_pair]
if vulkan_dep.found()
  inst_args += vashim_lib.full_path()
  inst_dep_targets += vashim_lib
endif
test_inst = executable('test-instance', 'test-instance.c', dependencies : dl_dep)
test('instance', test_inst, args : inst_args, depends : inst_dep_targets)

# 6: the decision core's rule for normalized shifted unmaps, at its boundaries
test('core', executable('test-core', 'test-core.c', 'vashim-core.c'))
