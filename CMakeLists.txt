# amyx-bazzline: out-of-tree amyx DSP plugins (BAZZLINE bass voice). Builds amyx's host side (the
# amyx-dsp harness, the LV2 bundles, ctest) with plugins/ as an extra plugin dir, plus the reference
# renderer tools/bazz_ref (BAZZLINE's original voice) and the validation test.
#   cmake -B build && cmake --build build -j && ctest --test-dir build
#   -DAMYX_LV2_ONLY=ON      only the LV2 bundles (see amyx/host/lv2/README.md)
cmake_minimum_required(VERSION 3.16)
project(amyx_bazzline C CXX)
set(CMAKE_CXX_STANDARD 17)
enable_testing()

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/amyx/host/CMakeLists.txt)
  message(FATAL_ERROR "amyx/ is empty: git submodule update --init")
endif()
set(AMYX_EXTRA_PLUGIN_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/plugins CACHE STRING "amyx out-of-tree plugin dirs")
# LV2: amyx's default bundle list covers bazz_voice (every extra plugin); our bit-exact case joins
# amyx's ctest lv2_bitexact
set(AMYX_LV2_BITEXACT_CASES ${CMAKE_CURRENT_SOURCE_DIR}/test/lv2_bitexact.sh CACHE STRING "lv2_bitexact cases")
add_subdirectory(amyx/host amyx)

if(NOT AMYX_LV2_ONLY)
  # the reference renderer: BAZZLINE's voice.c unmodified (gnu11, its own warnings off) + bazz_voice
  set(V ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bazzline)
  set(T ${V}/third_party/lxr02open/Core/DSPAudio)
  set(P ${CMAKE_CURRENT_SOURCE_DIR}/plugins/bazz_voice)
  add_executable(bazz_ref tools/bazz_ref.c ${V}/src/voice.c ${T}/wavetable.c
                 ${P}/bazz_voice.c ${P}/bazz_dsp.c ${P}/bazz_tables.c)
  target_include_directories(bazz_ref PRIVATE ${V}/src ${T} ${CMAKE_CURRENT_SOURCE_DIR}/amyx/dsp ${P})
  set_target_properties(bazz_ref PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
  # strict FP on both sides of the comparison (no contraction differences in the metric)
  target_compile_options(bazz_ref PRIVATE -w -ffp-contract=off -fno-fast-math)
  target_link_libraries(bazz_ref PRIVATE m)
  add_test(NAME bazz_ref_selftest COMMAND bazz_ref selftest)
  add_test(NAME bazz_validate COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/validate.sh ${CMAKE_BINARY_DIR})
  # the default MIDI CCs through amyx's slot host (get_param after CCs, maps first, CC 123)
  add_executable(bazz_cc_test test/cc_test.cpp)
  target_link_libraries(bazz_cc_test PRIVATE amyx_dsp_host)
  add_test(NAME bazz_cc COMMAND bazz_cc_test)
endif()
