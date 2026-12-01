cmake_minimum_required(VERSION 3.22)
project(o3_native LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)

# --- Rust backend ------------------------------------------------------------------------
# Corrosion builds the crate with cargo and links whatever system libraries it needs on each
# platform (IOKit/CoreFoundation on macOS, setupapi/hid etc. on Windows, pthread/dl on Linux).
include(FetchContent)
FetchContent_Declare(Corrosion
  GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
  GIT_TAG v0.5.1)
FetchContent_MakeAvailable(Corrosion)

corrosion_import_crate(MANIFEST_PATH backend/Cargo.toml CRATE_TYPES staticlib)

# Linux uses hidraw directly. ON = use hidapi like macOS / Windows (to test that code path).
option(O3_HIDAPI_ON_LINUX "Use hidapi on Linux too (testing)" OFF)
if(O3_HIDAPI_ON_LINUX)
  corrosion_set_features(o3_backend FEATURES hidapi-linux)
endif()

# --- C++ / Qt GUI ------------------------------------------------------------------------
add_executable(o3-native
  gui/main.cpp
  gui/Backend.cpp gui/Backend.h
  gui/MainWindow.cpp gui/MainWindow.h
  gui/Widgets.cpp gui/Widgets.h
  gui/Tables.h gui/o3_backend.h)
target_link_libraries(o3-native PRIVATE Qt6::Widgets o3_backend)

# System libraries hidapi needs. Corrosion only adds the ones Rust's std library needs, so
# these come from hidapi's build script (setupapi on Windows; hid.dll and cfgmgr32.dll are
# loaded at runtime).
if(APPLE)
  target_link_libraries(o3-native PRIVATE
    "-framework IOKit" "-framework CoreFoundation" "-framework AppKit")
elseif(WIN32)
  target_link_libraries(o3-native PRIVATE setupapi)
elseif(O3_HIDAPI_ON_LINUX)
  target_link_libraries(o3-native PRIVATE udev)
endif()

if(MSVC)
  # sources contain UTF-8 text (… “ ” ·)
  target_compile_options(o3-native PRIVATE /utf-8 /permissive-)
endif()
if(WIN32)
  set_target_properties(o3-native PROPERTIES WIN32_EXECUTABLE TRUE)  # no console window
elseif(APPLE)
  set_target_properties(o3-native PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "Glorious Model O 3"
    MACOSX_BUNDLE_GUI_IDENTIFIER "local.glorious.o3native")
  # macOS ties the Input Monitoring permission to the app's code signature. The linker's
  # automatic ad-hoc signature uses the binary name as identifier and changes on every build.
  # Sign the whole bundle with the bundle ID instead. With the default ad-hoc identity ("-") the
  # permission may still need re-granting after a rebuild; a real signing identity (Developer
  # ID, or a self-signed code-signing certificate from Keychain Access) keeps it.
  set(O3_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity for the macOS app (- = ad-hoc)")
  add_custom_command(TARGET o3-native POST_BUILD
    COMMAND codesign --force --deep -s "${O3_CODESIGN_IDENTITY}"
            --identifier local.glorious.o3native "$<TARGET_BUNDLE_DIR:o3-native>"
    COMMENT "Signing o3-native.app (${O3_CODESIGN_IDENTITY})"
    VERBATIM)
else()
  target_link_options(o3-native PRIVATE $<$<CONFIG:Release>:-s>)
endif()

install(TARGETS o3-native RUNTIME DESTINATION bin BUNDLE DESTINATION .)
