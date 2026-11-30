# SPDX-License-Identifier: MIT
# The implicit Vulkan layer that records present times. It needs the
# Vulkan headers only; the loader provides everything else at run time.
vulkan_dep = dependency('vulkan', required : get_option('vulkan_layer'), include_type : 'system')
if vulkan_dep.found()
  layer_lib = shared_library('VkLayer_ogkm_gpuwatch', files('blacklist.cpp', 'gputiming.cpp', 'layer.cpp'),
    dependencies : vulkan_dep.partial_dependency(compile_args : true, includes : true),
    gnu_symbol_visibility : 'hidden',
    install : true)

  # The installed manifest points at the installed library.
  configure_file(input : 'VkLayer_ogkm_gpuwatch.json.in',
    output : 'VkLayer_ogkm_gpuwatch.json',
    configuration : {'library_path' : get_option('prefix') / get_option('libdir')
                                      / 'libVkLayer_ogkm_gpuwatch.so'},
    install_dir : get_option('datadir') / 'vulkan' / 'implicit_layer.d')

  # One for trying the layer from the build directory, alone in its
  # directory: VK_ADD_IMPLICIT_LAYER_PATH=<build>/layer/devel
  subdir('devel')
endif
