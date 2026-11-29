cmake_minimum_required(VERSION 3.21)
project(o3_native LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)

# --- Rust backend: cargo builds a static library into the CMake build tree ---------------
set(RUST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/backend)
set(RUST_TARGET_DIR ${CMAKE_CURRENT_BINARY_DIR}/cargo)
set(RUST_LIB ${RUST_TARGET_DIR}/release/libo3_backend.a)
file(GLOB RUST_SOURCES ${RUST_DIR}/src/*.rs)

add_custom_command(
  OUTPUT ${RUST_LIB}
  COMMAND cargo build --release --lib --manifest-path ${RUST_DIR}/Cargo.toml
          --target-dir ${RUST_TARGET_DIR}
  DEPENDS ${RUST_SOURCES} ${RUST_DIR}/Cargo.toml
  COMMENT "Building Rust backend (cargo)"
  VERBATIM)
add_custom_target(o3_backend_build DEPENDS ${RUST_LIB})

add_library(o3_backend STATIC IMPORTED)
set_target_properties(o3_backend PROPERTIES IMPORTED_LOCATION ${RUST_LIB})
add_dependencies(o3_backend o3_backend_build)

# --- C++ / Qt GUI ------------------------------------------------------------------------
add_executable(o3-native
  gui/main.cpp
  gui/Backend.cpp gui/Backend.h
  gui/MainWindow.cpp gui/MainWindow.h
  gui/Widgets.cpp gui/Widgets.h
  gui/Tables.h gui/o3_backend.h)
target_link_libraries(o3-native PRIVATE Qt6::Widgets o3_backend pthread dl m)
target_link_options(o3-native PRIVATE $<$<CONFIG:Release>:-s>)

install(TARGETS o3-native RUNTIME DESTINATION bin)
