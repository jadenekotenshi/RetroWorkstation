# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.21)
project(RetroWorkstation VERSION 0.8.10 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Test)
qt_standard_project_setup()
add_compile_definitions(QT_NO_CAST_FROM_BYTEARRAY RW_VERSION="${PROJECT_VERSION}")

add_library(core STATIC
  src/options.cpp src/options.h
  src/vm.cpp src/vm.h
  src/import.cpp src/import.h
  src/lemu.cpp src/lemu.h
  src/engine.cpp src/engine.h
  src/traffic.cpp src/traffic.h
  src/combos.cpp src/combos.h
  src/archive.cpp src/archive.h
  src/exchange.cpp src/exchange.h
  src/localsocket.cpp src/localsocket.h
  src/runner.cpp src/runner.h)
target_include_directories(core PUBLIC src)
target_link_libraries(core PUBLIC Qt6::Core Qt6::Network)
if(WIN32)
  target_link_libraries(core PRIVATE ws2_32)
endif()
find_path(ZSTD_INCLUDE zstd.h REQUIRED)
find_library(ZSTD_LIBRARY NAMES zstd zstd_static REQUIRED)
target_include_directories(core PRIVATE ${ZSTD_INCLUDE})
target_link_libraries(core PRIVATE ${ZSTD_LIBRARY})
target_compile_options(core PUBLIC $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>)

add_library(gui STATIC
  src/ui.cpp src/ui.h
  src/mainwindow.cpp src/mainwindow.h
  src/importdialog.cpp src/importdialog.h
  src/guestbar.cpp src/guestbar.h
  src/guestwindow.cpp src/guestwindow.h
  src/exchangedialog.cpp src/exchangedialog.h
  src/screen.cpp src/screen.h src/keymap.h
  src/wizard.cpp src/wizard.h
  src/editor.cpp src/editor.h
  src/network.cpp src/network.h
  src/controllers.cpp src/controllers.h
  src/settingsdialog.cpp src/settingsdialog.h)
target_link_libraries(gui PUBLIC core Qt6::Widgets)
if(APPLE)
  enable_language(OBJCXX)
  target_sources(gui PRIVATE src/screen_mac.mm src/screen_mac.h)
  target_link_libraries(gui PUBLIC "-framework AppKit" "-framework CoreGraphics")
endif()
qt_add_executable(RetroWorkstation src/main.cpp)
qt_add_resources(RetroWorkstation templates PREFIX / FILES templates/lemu.json templates/engines.json templates/ss20-nvram.bin)
target_link_libraries(RetroWorkstation PRIVATE gui)
if(APPLE)
  target_sources(RetroWorkstation PRIVATE packaging/macos/RetroWorkstation.icns)
  set_source_files_properties(packaging/macos/RetroWorkstation.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  set_target_properties(RetroWorkstation PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in)
endif()
if(WIN32)
  enable_language(RC)
  target_sources(RetroWorkstation PRIVATE packaging/windows/RetroWorkstation.rc)
endif()
set_target_properties(RetroWorkstation PROPERTIES
  WIN32_EXECUTABLE ON MACOSX_BUNDLE ON
  MACOSX_BUNDLE_BUNDLE_NAME RetroWorkstation
  MACOSX_BUNDLE_GUI_IDENTIFIER io.github.jadenekotenshi.RetroWorkstation
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
install(TARGETS RetroWorkstation BUNDLE DESTINATION . RUNTIME DESTINATION bin)
if(UNIX AND NOT APPLE)
  include(packaging/linux/package.cmake)
endif()

enable_testing()
# Each program has its own name for the templates: with one name, a parallel make
# writes the same file several times while it is being compiled.
qt_add_executable(test_core tests/test_core.cpp)
qt_add_resources(test_core templates_test_core PREFIX / FILES templates/lemu.json templates/engines.json templates/ss20-nvram.bin)
target_link_libraries(test_core PRIVATE core Qt6::Test)
add_test(NAME core COMMAND test_core)
# Uses real lemu binaries: set RW_TEST_LEMU to one or more folders.
qt_add_executable(test_lemu tests/test_lemu.cpp)
qt_add_resources(test_lemu templates_test_lemu PREFIX / FILES templates/lemu.json templates/engines.json templates/ss20-nvram.bin)
target_link_libraries(test_lemu PRIVATE core Qt6::Test)
add_test(NAME lemu COMMAND test_lemu)
# Uses real IRIS, es40 and Previous: set RW_TEST_ENGINES to their folders.
qt_add_executable(test_engine tests/test_engine.cpp)
qt_add_resources(test_engine templates_test_engine PREFIX / FILES templates/lemu.json templates/engines.json templates/ss20-nvram.bin)
target_link_libraries(test_engine PRIVATE core Qt6::Test)
add_test(NAME engine COMMAND test_engine)
qt_add_executable(test_gui tests/test_gui.cpp)
qt_add_resources(test_gui templates_test_gui PREFIX / FILES templates/lemu.json templates/engines.json templates/ss20-nvram.bin)
target_link_libraries(test_gui PRIVATE gui Qt6::Test)
add_test(NAME gui COMMAND test_gui)
set_tests_properties(core lemu engine gui PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
