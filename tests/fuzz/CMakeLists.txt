cmake_minimum_required(VERSION 3.22)
project(miu_fuzz LANGUAGES CXX)

include(CTest)
set(MIU_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
find_package(Python3 COMPONENTS Interpreter)
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja" AND Python3_Interpreter_FOUND)
  execute_process(COMMAND ${Python3_EXECUTABLE}
    ${MIU_ROOT}/tests/msvc_include_prefix.py ${CMAKE_CXX_COMPILER}
    ${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/miu_fuzz_include_probe.cpp
    OUTPUT_VARIABLE CMAKE_CL_SHOWINCLUDES_PREFIX
    ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(MIU_ENABLE_LIBFUZZER "Link Clang libFuzzer engine (-fsanitize=fuzzer) instead of standalone corpus runner" ON)
option(MIU_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" ON)
option(MIU_FUZZ_INJECT_TEST_BUG "Intentionally inject a test failure to verify CI gate detection" OFF)

set(MIU_SANITIZER_COMPILE_FLAGS "")
set(MIU_SANITIZER_LINK_FLAGS "")

if(MSVC)
  add_compile_options(/utf-8 /bigobj $<$<NOT:$<CONFIG:Debug>>:/O1>)
  if(MIU_ENABLE_SANITIZERS)
    list(APPEND MIU_SANITIZER_COMPILE_FLAGS /fsanitize=address)
  endif()
else()
  add_compile_options(-O1 -g -fno-omit-frame-pointer)
  if(MIU_ENABLE_SANITIZERS)
    list(APPEND MIU_SANITIZER_COMPILE_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all)
    list(APPEND MIU_SANITIZER_LINK_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all)
  endif()
  if(MIU_ENABLE_LIBFUZZER)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      message(FATAL_ERROR "MIU_ENABLE_LIBFUZZER=ON requires Clang (clang++). Pass -DMIU_ENABLE_LIBFUZZER=OFF for standalone corpus replay.")
    endif()
    list(APPEND MIU_SANITIZER_COMPILE_FLAGS -fsanitize=fuzzer-no-link)
  endif()
endif()

add_library(miu_fuzz_ced STATIC
  ${MIU_ROOT}/include/compact_enc_det/compact_enc_det.cc
  ${MIU_ROOT}/include/compact_enc_det/compact_enc_det_hint_code.cc
  ${MIU_ROOT}/include/util/encodings/encodings.cc
  ${MIU_ROOT}/include/util/languages/languages.cc)
target_include_directories(miu_fuzz_ced PUBLIC ${MIU_ROOT}/include)
target_compile_options(miu_fuzz_ced PRIVATE ${MIU_SANITIZER_COMPILE_FLAGS})

add_library(miu_fuzz_editor_core STATIC
  ${MIU_ROOT}/macOS/miu_macOS/EditorCore.cpp)
target_include_directories(miu_fuzz_editor_core PUBLIC
  ${MIU_ROOT}/include
  ${MIU_ROOT}/macOS/miu_macOS)
target_compile_options(miu_fuzz_editor_core PRIVATE ${MIU_SANITIZER_COMPILE_FLAGS})
target_link_libraries(miu_fuzz_editor_core PUBLIC miu_fuzz_ced)
if(APPLE)
  target_link_libraries(miu_fuzz_editor_core PUBLIC
    "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics")
elseif(UNIX)
  find_package(Iconv REQUIRED)
  target_link_libraries(miu_fuzz_editor_core PUBLIC Iconv::Iconv)
endif()

function(miu_add_fuzz_target target_name source_file corpus_subdir)
  if(MIU_ENABLE_LIBFUZZER)
    add_executable(${target_name} ${source_file})
  else()
    add_executable(${target_name} ${source_file} fuzz_corpus_runner.cpp)
  endif()

  target_include_directories(${target_name} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(${target_name} SYSTEM PRIVATE
    ${MIU_ROOT}/include
    ${MIU_ROOT}/macOS/miu_macOS)

  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 ${MIU_SANITIZER_COMPILE_FLAGS})
  else()
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Werror ${MIU_SANITIZER_COMPILE_FLAGS})
  endif()

  if(MIU_FUZZ_INJECT_TEST_BUG)
    target_compile_definitions(${target_name} PRIVATE MIU_FUZZ_INJECT_TEST_BUG=1)
  endif()

  if(MIU_ENABLE_LIBFUZZER)
    target_link_options(${target_name} PRIVATE -fsanitize=fuzzer ${MIU_SANITIZER_LINK_FLAGS})
    add_test(
      NAME ${target_name}_corpus
      COMMAND ${target_name} -runs=0 -timeout=2 -rss_limit_mb=512
              "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${corpus_subdir}")
  else()
    target_link_options(${target_name} PRIVATE ${MIU_SANITIZER_LINK_FLAGS})
    add_test(
      NAME ${target_name}_corpus
      COMMAND ${target_name} "${CMAKE_CURRENT_SOURCE_DIR}/corpus/${corpus_subdir}")
  endif()
  set_tests_properties(${target_name}_corpus PROPERTIES TIMEOUT 120)
endfunction()

miu_add_fuzz_target(fuzz_core_piecetable fuzz_core_piecetable.cpp core_piecetable)
target_link_libraries(fuzz_core_piecetable PRIVATE miu_fuzz_editor_core)

miu_add_fuzz_target(fuzz_regex_safety fuzz_regex_safety.cpp regex_safety)

miu_add_fuzz_target(fuzz_syntax_emmet fuzz_syntax_emmet.cpp syntax_emmet)

miu_add_fuzz_target(fuzz_preview_pele_math fuzz_preview_pele_math.cpp preview_pele_math)

# Connect upstream include/compact_enc_det/compact_enc_det_fuzz_test.cc under ASan + UBSan
add_executable(ced_upstream_fuzz_test
  ${MIU_ROOT}/include/compact_enc_det/compact_enc_det_fuzz_test.cc
  ced_fuzz_main.cpp)
target_include_directories(ced_upstream_fuzz_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/gtest_shim
  ${MIU_ROOT}/include)
target_compile_options(ced_upstream_fuzz_test PRIVATE ${MIU_SANITIZER_COMPILE_FLAGS})
target_link_options(ced_upstream_fuzz_test PRIVATE ${MIU_SANITIZER_LINK_FLAGS})
target_link_libraries(ced_upstream_fuzz_test PRIVATE miu_fuzz_ced)
add_test(NAME ced_upstream_fuzz_test COMMAND ced_upstream_fuzz_test)
set_tests_properties(ced_upstream_fuzz_test PROPERTIES TIMEOUT 60)

# When building with libFuzzer, also build a fast standalone-runner target so every PR
# verifies fuzz_corpus_runner.cpp and fallback FuzzedDataProvider in a single build pass.
if(MIU_ENABLE_LIBFUZZER)
  set(MIU_STANDALONE_SAN_FLAGS "")
  if(MIU_ENABLE_SANITIZERS AND NOT MSVC)
    set(MIU_STANDALONE_SAN_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all)
  endif()
  add_executable(fuzz_standalone_runner_smoke fuzz_regex_safety.cpp fuzz_corpus_runner.cpp)
  target_compile_definitions(fuzz_standalone_runner_smoke PRIVATE MIU_FORCE_FALLBACK_FDP=1)
  target_include_directories(fuzz_standalone_runner_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(fuzz_standalone_runner_smoke SYSTEM PRIVATE ${MIU_ROOT}/include)
  target_compile_options(fuzz_standalone_runner_smoke PRIVATE -Wall -Wextra -Werror ${MIU_STANDALONE_SAN_FLAGS})
  target_link_options(fuzz_standalone_runner_smoke PRIVATE ${MIU_STANDALONE_SAN_FLAGS})
  add_test(
    NAME fuzz_standalone_runner_smoke
    COMMAND fuzz_standalone_runner_smoke "${CMAKE_CURRENT_SOURCE_DIR}/corpus/regex_safety")
  set_tests_properties(fuzz_standalone_runner_smoke PROPERTIES TIMEOUT 60)
endif()
