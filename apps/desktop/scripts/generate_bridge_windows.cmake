cmake_minimum_required(VERSION 3.21)

# cxx brings the matching generator into Cargo.lock, but not onto PATH.
execute_process(COMMAND cargo fetch --locked COMMAND_ERROR_IS_FATAL ANY)
if(DEFINED ENV{CARGO_HOME})
  file(TO_CMAKE_PATH "$ENV{CARGO_HOME}" cargo_home)
else()
  file(TO_CMAKE_PATH "$ENV{USERPROFILE}/.cargo" cargo_home)
endif()
file(GLOB manifest "${cargo_home}/registry/src/*/cxxbridge-cmd-1.0.195/Cargo.toml")
list(LENGTH manifest count)
if(NOT count EQUAL 1)
  message(FATAL_ERROR "Expected exactly one locked cxxbridge-cmd 1.0.195 source in ${cargo_home}")
endif()

file(MAKE_DIRECTORY "${OUTPUT_DIR}/rust")
set(generator cargo run --quiet --locked --manifest-path "${manifest}" --target-dir "${OUTPUT_DIR}/cargo" --)
execute_process(COMMAND ${generator} crates/safeparts_desktop_bridge/src/bridge.rs
  -o "${OUTPUT_DIR}/bridge.rs.cc" -o "${OUTPUT_DIR}/bridge.rs.h" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${generator} --header -o "${OUTPUT_DIR}/rust/cxx.h" COMMAND_ERROR_IS_FATAL ANY)
