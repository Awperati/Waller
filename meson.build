project('waller', ['cpp', 'c'], version: '0.1.0', default_options: ['cpp_std=c++20', 'buildtype=release', 'warning_level=1', 'b_ndebug=false'])
deps = []
foreach d : ['x11', 'xrandr', 'epoxy', 'egl', 'liblz4', 'libpng', 'libjpeg', 'freetype2', 'harfbuzz', 'fontconfig', 'wayland-client', 'wayland-egl', 'libpulse-simple', 'libpipewire-0.3', 'threads', 'dl']
  deps += dependency(d)
endforeach
cpp = meson.get_compiler('cpp')
add_project_arguments('-Wno-misleading-indentation', language: 'cpp')
# Debian 12's libshaderc.so leaves out the libraries it needs itself.
shaderc = [dependency('shaderc')]
if not cpp.links('#include <shaderc/shaderc.h>\nint main() { return shaderc_compiler_initialize() == nullptr; }', dependencies: shaderc, name: 'shaderc works alone')
  foreach l : ['glslang', 'MachineIndependent', 'GenericCodeGen', 'OSDependent', 'OGLCompiler', 'HLSL', 'SPIRV', 'SPIRV-Tools-opt', 'SPIRV-Tools']
    shaderc += cpp.find_library(l, required: false)
  endforeach
endif
deps += shaderc
common = static_library('common', 'src/util.cpp', 'src/vfs.cpp', 'src/texture.cpp', 'src/shader.cpp', 'src/egl.cpp', dependencies: deps)
executable('waller-shadertest', 'src/shadertest.cpp', link_with: common, dependencies: deps)
scene = static_library('scene', 'src/scene.cpp', 'src/material.cpp', 'src/model.cpp', 'src/particles.cpp', 'src/text.cpp', 'src/script.cpp', 'src/sound.cpp', dependencies: deps)
executable('waller-shot', 'src/shot.cpp', link_with: [scene, common], dependencies: deps)

wp = dependency('wayland-protocols').get_variable('pkgdatadir')
scanner = find_program('wayland-scanner')
protos = []
foreach p : [['xdg-shell', wp / 'stable/xdg-shell/xdg-shell.xml'], ['viewporter', wp / 'stable/viewporter/viewporter.xml'], ['fractional-scale-v1', wp / 'staging/fractional-scale/fractional-scale-v1.xml'], ['wlr-layer-shell', 'proto/wlr-layer-shell-unstable-v1.xml']]
  protos += custom_target(p[0] + '-h', input: p[1], output: p[0] + '-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
  protos += custom_target(p[0] + '-c', input: p[1], output: p[0] + '-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach
executable('waller-scene', 'src/main.cpp', 'src/wayland.cpp', 'src/stream.cpp', 'src/x11.cpp', protos, link_with: [scene, common], dependencies: deps, install: true)
