cmake_minimum_required(VERSION 3.21)
project(safeparts_desktop VERSION 0.1.0 LANGUAGES CXX)
if(APPLE)
  enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "15.5" CACHE STRING "Development-host deployment target" FORCE)
endif()

if(WIN32)
  if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL 13.1.0
      AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x86_64" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    # Qt's binutils 2.39 cannot parse the exclusion directives in Rust 1.93 objects.
    execute_process(COMMAND rustc --print sysroot OUTPUT_VARIABLE rust_root
                    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    file(TO_CMAKE_PATH "${rust_root}/lib/rustlib/x86_64-pc-windows-gnu/bin/self-contained" rust_bin)
    if(NOT EXISTS "${rust_bin}/ld.exe")
      message(FATAL_ERROR "Expected the Rust GNU x64 linker in ${rust_bin}")
    endif()
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-fstack-protector-strong>")
    add_link_options("-B${rust_bin}/" "$<$<CONFIG:Release>:-s>")
  elseif(MSVC AND MSVC_CXX_ARCHITECTURE_ID MATCHES "^(x64|ARM64)$")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/Zc:__cplusplus;/permissive->")
  else()
    message(FATAL_ERROR "Use MinGW GCC 13.1.0 x64 or native MSVC x64 or ARM64")
  endif()
  find_package(Qt6 6.9.1 EXACT REQUIRED COMPONENTS Widgets Test)
  add_compile_definitions(NOMINMAX)
else()
  find_package(Qt6 6.9 REQUIRED COMPONENTS Widgets Test)
  # Keep headers aligned with the selected Qt package when another Qt installation
  # exists in the compiler's implicit /usr/local include search path.
  get_filename_component(QT_SELECTED_PREFIX "${Qt6_DIR}/../../.." ABSOLUTE)
  include_directories(BEFORE "${QT_SELECTED_PREFIX}/include")
  add_compile_options("-I${QT_SELECTED_PREFIX}/include" -Wall -Wextra -Wpedantic -Werror)
endif()

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DESKTOP_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated" CACHE PATH "Generated CXX bridge directory")
set(GENERATED_DIR "${DESKTOP_GENERATED_DIR}")
set(BRIDGE_SOURCE "${REPO_ROOT}/crates/safeparts_desktop_bridge/src/bridge.rs")
set(DESKTOP_RUST_TARGET_DIR "${REPO_ROOT}/target" CACHE PATH "Cargo target directory for the desktop bridge")
set(RUST_LIBRARY "${DESKTOP_RUST_TARGET_DIR}/release/${CMAKE_STATIC_LIBRARY_PREFIX}safeparts_desktop_bridge${CMAKE_STATIC_LIBRARY_SUFFIX}")

if(WIN32)
  set(BRIDGE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_bridge_windows.cmake")
  set(GENERATE_BRIDGE "${CMAKE_COMMAND}" "-DOUTPUT_DIR=${GENERATED_DIR}" -P "${BRIDGE_SCRIPT}")
  set(CARGO_COMMAND cargo)
else()
  set(BRIDGE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_bridge.sh")
  set(GENERATE_BRIDGE "${BRIDGE_SCRIPT}" "${REPO_ROOT}" "${GENERATED_DIR}")
  set(CARGO_COMMAND "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}" mise exec -- cargo)
endif()
add_custom_command(
  OUTPUT "${GENERATED_DIR}/bridge.rs.cc" "${GENERATED_DIR}/bridge.rs.h" "${GENERATED_DIR}/rust/cxx.h"
  COMMAND ${GENERATE_BRIDGE}
  WORKING_DIRECTORY "${REPO_ROOT}"
  DEPENDS "${BRIDGE_SOURCE}" "${BRIDGE_SCRIPT}" "${REPO_ROOT}/Cargo.lock"
  VERBATIM
)
add_custom_target(desktop-bridge-generated DEPENDS
  "${GENERATED_DIR}/bridge.rs.cc" "${GENERATED_DIR}/bridge.rs.h" "${GENERATED_DIR}/rust/cxx.h")

add_custom_target(desktop-rust ALL
  COMMAND ${CMAKE_COMMAND} -E env "CARGO_TARGET_DIR=${DESKTOP_RUST_TARGET_DIR}"
          ${CARGO_COMMAND} build --release --locked -p safeparts_desktop_bridge
  WORKING_DIRECTORY "${REPO_ROOT}"
  BYPRODUCTS "${RUST_LIBRARY}"
  VERBATIM
)
add_dependencies(desktop-rust desktop-bridge-generated)
add_library(safeparts-rust STATIC IMPORTED GLOBAL)
set_target_properties(safeparts-rust PROPERTIES IMPORTED_LOCATION "${RUST_LIBRARY}")
add_dependencies(safeparts-rust desktop-rust)
if(WIN32)
  # Rust std and getrandom native dependencies also apply to the standalone CXX contract.
  target_link_libraries(safeparts-rust INTERFACE advapi32 bcrypt ntdll synchronization userenv ws2_32)
endif()

add_library(desktop-ui STATIC
  src/allocation_policy.cpp
  src/allocation_policy.h
  src/desktop_style.cpp
  src/desktop_style.h
  src/desktop_window.cpp
  src/desktop_window.h
  src/exact_text_edit.cpp
  src/exact_text_edit.h
  src/file_io.cpp
  src/file_io.h
  src/rust_worker.cpp
  src/rust_worker.h
  src/secure_byte_buffer.cpp
  src/secure_byte_buffer.h
  src/segmented_share_view.cpp
  src/segmented_share_view.h
  "${GENERATED_DIR}/bridge.rs.cc"
)
if(WIN32)
  target_sources(desktop-ui PRIVATE src/clipboard_windows.cpp)
  target_link_libraries(desktop-ui PRIVATE advapi32 user32)
elseif(APPLE)
  target_sources(desktop-ui PRIVATE src/clipboard_write.cpp src/clipboard_mac.mm src/window_chrome_mac.mm)
  target_link_libraries(desktop-ui PRIVATE "-framework AppKit")
else()
  target_sources(desktop-ui PRIVATE src/clipboard_write.cpp src/clipboard_qt.cpp)
endif()
add_dependencies(desktop-ui desktop-rust)
target_include_directories(desktop-ui PUBLIC src "${GENERATED_DIR}")
target_compile_definitions(desktop-ui PUBLIC SAFEPARTS_DESKTOP_VERSION="${PROJECT_VERSION}")
set_target_properties(desktop-ui PROPERTIES NO_SYSTEM_FROM_IMPORTED ON)
target_link_libraries(desktop-ui PUBLIC Qt6::Widgets safeparts-rust)

if(APPLE)
  set_source_files_properties(resources/Safeparts.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(safeparts-desktop MACOSX_BUNDLE src/main.cpp resources/Safeparts.icns)
elseif(WIN32)
  set_source_files_properties(resources/Safeparts.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/Safeparts.ico")
  # Qt6::Core supplies Qt's WinMain for WIN32 executables.
  add_executable(safeparts-desktop WIN32 src/main.cpp resources/Safeparts.rc)
  if(MINGW)
    set_property(SOURCE resources/Safeparts.rc APPEND PROPERTY OBJECT_DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/resources/Safeparts.manifest")
  endif()
  target_include_directories(safeparts-desktop PRIVATE resources)
else()
  add_executable(safeparts-desktop src/main.cpp)
endif()
set_target_properties(safeparts-desktop PROPERTIES
  NO_SYSTEM_FROM_IMPORTED ON
  OUTPUT_NAME Safeparts
  MACOSX_BUNDLE_BUNDLE_NAME Safeparts
  MACOSX_BUNDLE_GUI_IDENTIFIER org.connectedloops.safeparts.experimental
  MACOSX_BUNDLE_BUNDLE_VERSION 7
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in"
)
target_link_libraries(safeparts-desktop PRIVATE desktop-ui)
if(APPLE)
  install(TARGETS safeparts-desktop BUNDLE DESTINATION . COMPONENT desktop)
endif()

include(CTest)
if(BUILD_TESTING)
  if(APPLE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME desktop-package-safety
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/package_macos_test.py")
  endif()

  add_executable(desktop-bridge-contract tests/bridge_contract.cpp "${GENERATED_DIR}/bridge.rs.cc")
  add_dependencies(desktop-bridge-contract desktop-rust)
  target_include_directories(desktop-bridge-contract PRIVATE "${GENERATED_DIR}")
  target_link_libraries(desktop-bridge-contract PRIVATE safeparts-rust)
  target_compile_definitions(desktop-bridge-contract PRIVATE SAFEPARTS_REPO_ROOT="${REPO_ROOT}")
  add_test(NAME desktop-bridge-contract COMMAND desktop-bridge-contract)

  add_executable(desktop-file-io tests/file_io.cpp src/file_io.cpp src/secure_byte_buffer.cpp)
  set_target_properties(desktop-file-io PROPERTIES NO_SYSTEM_FROM_IMPORTED ON)
  target_include_directories(desktop-file-io PRIVATE src)
  target_link_libraries(desktop-file-io PRIVATE Qt6::Test)
  if(WIN32)
    target_link_libraries(desktop-file-io PRIVATE advapi32)
  else()
    target_compile_options(desktop-file-io PRIVATE
      -Wno-c++20-attribute-extensions -Wno-variadic-macro-arguments-omitted)
  endif()
  add_test(NAME desktop-file-io COMMAND desktop-file-io)

  add_executable(desktop-paste-admission
    tests/exact_text_edit_paste.cpp
    src/exact_text_edit.cpp
  )
  set_target_properties(desktop-paste-admission PROPERTIES NO_SYSTEM_FROM_IMPORTED ON)
  target_include_directories(desktop-paste-admission PRIVATE src)
  target_link_libraries(desktop-paste-admission PRIVATE Qt6::Widgets Qt6::Test)
  add_test(NAME desktop-paste-admission COMMAND desktop-paste-admission)
  set_tests_properties(desktop-paste-admission PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(desktop-actions tests/desktop_actions.cpp)
  if(APPLE)
    target_sources(desktop-actions PRIVATE tests/raw_clipboard_mac.mm)
  endif()
  set_target_properties(desktop-actions PROPERTIES NO_SYSTEM_FROM_IMPORTED ON)
  target_link_libraries(desktop-actions PRIVATE desktop-ui Qt6::Test)
  target_compile_definitions(desktop-actions PRIVATE SAFEPARTS_REPO_ROOT="${REPO_ROOT}")
  if(WIN32)
    add_test(NAME desktop-file-roundtrip COMMAND desktop-actions fileCommandsUseOnlyTheCurrentOperation)
    add_test(NAME desktop-format-menu COMMAND desktop-actions checkedFormatMenuSupportsKeyboardAndReset)
    set_tests_properties(desktop-file-roundtrip desktop-format-menu PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    set_property(TEST desktop-paste-admission desktop-file-roundtrip desktop-format-menu
      APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    option(DESKTOP_ACTIONS_TEST "Run native Windows UI tests that overwrite the clipboard" OFF)
  endif()
  if(NOT WIN32 OR (DESKTOP_ACTIONS_TEST AND NOT MINGW))
    add_test(NAME desktop-actions COMMAND desktop-actions)
    if(WIN32)
      set_tests_properties(desktop-actions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    elseif(APPLE)
      set_tests_properties(desktop-actions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
    endif()
  endif()
endif()
