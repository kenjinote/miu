cmake_minimum_required(VERSION 3.22)
project(miu_tests LANGUAGES CXX)

include(CTest)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
  execute_process(COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/msvc_include_prefix.py ${CMAKE_CXX_COMPILER}
    ${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/miu_include_probe.cpp
    OUTPUT_VARIABLE CMAKE_CL_SHOWINCLUDES_PREFIX
    ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(MIU_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
option(MIU_TEST_AVX2 "Build tests with AVX2 (requires an AVX2 host to run)" OFF)
option(MIU_TEST_SCALAR "Disable MiuCore SIMD paths for parity testing" OFF)
if(MIU_TEST_AVX2 AND MIU_TEST_SCALAR)
  message(FATAL_ERROR "Choose AVX2 or scalar, not both")
endif()

# Build the checked-in CED sources; no downloaded test framework or host .lib.
add_library(miu_ced STATIC
  ${MIU_ROOT}/include/compact_enc_det/compact_enc_det.cc
  ${MIU_ROOT}/include/compact_enc_det/compact_enc_det_hint_code.cc
  ${MIU_ROOT}/include/util/encodings/encodings.cc
  ${MIU_ROOT}/include/util/languages/languages.cc)
target_include_directories(miu_ced PUBLIC ${MIU_ROOT}/include)

add_library(miu_test_options INTERFACE)
target_include_directories(miu_test_options INTERFACE
  ${MIU_ROOT}/include ${MIU_ROOT}/macOS/miu_macOS ${CMAKE_CURRENT_SOURCE_DIR}/unit)
if(MSVC)
  target_compile_options(miu_test_options INTERFACE /W4 /utf-8 /bigobj $<$<CONFIG:Release>:/O1>)
  target_compile_options(miu_ced PRIVATE /utf-8)
else()
  target_compile_options(miu_test_options INTERFACE -Wall -Wextra $<$<CONFIG:Release>:-O1>)
endif()
if(MIU_TEST_AVX2)
  if(MSVC)
    target_compile_options(miu_test_options INTERFACE /arch:AVX2)
  else()
    target_compile_options(miu_test_options INTERFACE -mavx2)
  endif()
endif()
if(MIU_TEST_SCALAR)
  target_compile_definitions(miu_test_options INTERFACE MIU_CORE_FORCE_SCALAR=1)
endif()

add_library(miu_editor_core STATIC ${MIU_ROOT}/macOS/miu_macOS/EditorCore.cpp)
target_link_libraries(miu_editor_core PUBLIC miu_ced miu_test_options)
if(APPLE)
  target_link_libraries(miu_editor_core PUBLIC
    "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics")
elseif(UNIX)
  find_package(Iconv REQUIRED)
  target_link_libraries(miu_editor_core PUBLIC Iconv::Iconv)
endif()

function(miu_test name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE miu_test_options)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 120)
endfunction()

miu_test(editor_core ${MIU_ROOT}/macOS/tests/test_macos_editor_core.cpp)
target_link_libraries(editor_core PRIVATE miu_editor_core)
miu_test(core unit/test_core.cpp)
miu_test(command_palette unit/test_command_palette.cpp)
target_link_libraries(command_palette PRIVATE miu_editor_core)
miu_test(syntax_emmet unit/test_syntax_emmet.cpp)
miu_test(encodings unit/test_encodings.cpp)
target_link_libraries(encodings PRIVATE miu_editor_core)
miu_test(link_extract unit/test_link_extract.cpp)
miu_test(rendering unit/test_rendering.cpp)
target_compile_definitions(rendering PRIVATE MIU_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set_tests_properties(rendering PROPERTIES
  FIXTURES_SETUP rendered_xml WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME rendered_xml COMMAND ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/verify_xml.py ${CMAKE_CURRENT_BINARY_DIR}/rendered)
set_tests_properties(rendered_xml PROPERTIES FIXTURES_REQUIRED rendered_xml TIMEOUT 30)
add_test(NAME source_encoding COMMAND ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/verify_source_encoding.py ${MIU_ROOT}/Source.cpp)
