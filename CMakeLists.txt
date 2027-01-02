cmake_minimum_required(VERSION 3.21)
project(LibreMaterials VERSION 0.2.5 LANGUAGES CXX)
# LibreMaterials: one battery-materials sample's evidence across techniques (analysis only, no drivers).
#   src/core: data model, evidence rule, file suggestions (Qt Core; knows no other program)
#   src/link: one small library per linked program core (lm_xrd, lm_xps, lm_ir, lm_raman, lm_thermal): the only code that sees its headers
#   src/gui:  the window (Qt Widgets); src/cli: librematerials-cli, which drives the open window (--remote)
# The analysis itself lives in the sibling programs' src/core and is compiled from there (cmake/cores.cmake).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.2 REQUIRED COMPONENTS Core Widgets Network)
add_compile_definitions(LIBREMATERIALS_VERSION="${PROJECT_VERSION}")
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  add_compile_definitions(NOMINMAX)
else()
  add_compile_options(-Wall -Wextra)
endif()

include(cmake/cores.cmake)   # xrd_core, xps_core, ir_analysis, raman_analysis, thermal_core from the siblings (one source)

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(lm_core STATIC ${CORE_SOURCES})
target_include_directories(lm_core PUBLIC src)
target_link_libraries(lm_core PUBLIC Qt6::Core)

# Adapters: each links one program core PRIVATELY, so that core's include root (src/, with core/*.h names that
# repeat across programs) never reaches any other target. Their headers use lm types only.
add_library(lm_xrd STATIC src/link/xrdlink.cpp src/link/xrdlink.h resources/lmphases.qrc)   # with the private reference phases
target_link_libraries(lm_xrd PUBLIC lm_core PRIVATE xrd_core)
# one file to send: project and data in a zip (LibreXRD's zip reader)
add_library(lm_pack STATIC src/link/pack.cpp src/link/pack.h)
target_link_libraries(lm_pack PUBLIC lm_core PRIVATE xrd_core)
add_library(lm_xps STATIC src/link/xpslink.cpp src/link/xpslink.h resources/lmspecies.qrc)   # with the private species
target_link_libraries(lm_xps PUBLIC lm_core PRIVATE xps_core)
add_library(lm_ir STATIC src/link/irlink.cpp src/link/irlink.h)
target_link_libraries(lm_ir PUBLIC lm_core PRIVATE ir_analysis)
add_library(lm_raman STATIC src/link/ramanlink.cpp src/link/ramanlink.h)
target_link_libraries(lm_raman PUBLIC lm_core PRIVATE raman_analysis)
add_library(lm_thermal STATIC src/link/thermallink.cpp src/link/thermallink.h)
target_link_libraries(lm_thermal PUBLIC lm_core PRIVATE thermal_core)
# LibreXRD's search window for the open structure database
add_library(lm_cod STATIC src/link/codlink.cpp src/link/codlink.h ${LIBREXRD_DIR}/src/gui/coddialog.cpp ${LIBREXRD_DIR}/src/gui/coddialog.h)
target_link_libraries(lm_cod PUBLIC lm_core Qt6::Widgets PRIVATE xrd_core Qt6::Network)
add_library(lm_cycle STATIC src/link/cyclelink.cpp src/link/cyclelink.h)
target_link_libraries(lm_cycle PUBLIC lm_core PRIVATE echem_core)
add_library(lm_eds STATIC src/link/edslink.cpp src/link/edslink.h)
target_link_libraries(lm_eds PUBLIC lm_core PRIVATE eds_core)

file(GLOB GUI_SOURCES CONFIGURE_DEPENDS src/gui/*.cpp src/gui/*.h src/app/*.cpp src/app/*.h)
qt_add_executable(librematerials WIN32 MACOSX_BUNDLE ${GUI_SOURCES})
qt_add_resources(librematerials res PREFIX "/" BASE resources FILES resources/theme.qss resources/icon.png resources/help/instructions.html
                 resources/help/methods.html resources/fonts/Inter-Regular.ttf resources/fonts/Inter-Medium.ttf
                 resources/fonts/Inter-SemiBold.ttf resources/fonts/Inter-Bold.ttf resources/fonts/JetBrainsMono-Regular.ttf
                 resources/fonts/JetBrainsMono-SemiBold.ttf)
target_link_libraries(librematerials PRIVATE lm_core lm_pack lm_xrd lm_xps lm_ir lm_raman lm_thermal lm_cycle lm_eds lm_cod Qt6::Widgets)
set_target_properties(librematerials PROPERTIES OUTPUT_NAME LibreMaterials)
target_link_libraries(librematerials PRIVATE Qt6::Network)   # the local socket of the commands from outside
add_executable(librematerials-cli src/cli/main.cpp)
target_include_directories(librematerials-cli PRIVATE src)
target_link_libraries(librematerials-cli PRIVATE Qt6::Core Qt6::Network)

enable_testing()
add_executable(test_materials tests/test_materials.cpp)
target_link_libraries(test_materials PRIVATE lm_core lm_pack lm_xrd lm_xps lm_ir lm_raman lm_thermal lm_cycle lm_eds eds_core)
target_compile_definitions(test_materials PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data" LM_DOCS="${CMAKE_CURRENT_SOURCE_DIR}/docs")
add_test(NAME materials COMMAND test_materials)
add_executable(test_xrdlink tests/test_xrdlink.cpp)   # calculated patterns, so it sees LibreXRD's headers
target_link_libraries(test_xrdlink PRIVATE lm_xrd xrd_core)
add_test(NAME xrdlink COMMAND test_xrdlink)

set(WINDOW_SOURCES ${GUI_SOURCES})
list(FILTER WINDOW_SOURCES EXCLUDE REGEX "src/gui/main\\.cpp$")
add_executable(test_window tests/test_window.cpp ${WINDOW_SOURCES})   # the window itself: import list, menus of the table
target_link_libraries(test_window PRIVATE lm_core lm_pack lm_xrd lm_xps lm_ir lm_raman lm_thermal lm_cycle lm_eds lm_cod Qt6::Widgets Qt6::Network)
add_test(NAME window COMMAND test_window)
set_tests_properties(window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# the window driven from outside: every control has a command, a second window is refused, the real librematerials-cli
add_executable(test_remote tests/test_remote.cpp ${WINDOW_SOURCES})
target_link_libraries(test_remote PRIVATE lm_core lm_pack lm_xrd lm_xps lm_ir lm_raman lm_thermal lm_cycle lm_eds lm_cod Qt6::Widgets Qt6::Network)
qt_add_resources(test_remote testres PREFIX "/" BASE resources FILES resources/theme.qss resources/icon.png resources/help/instructions.html resources/help/methods.html)
add_test(NAME window-remote COMMAND test_remote $<TARGET_FILE:librematerials-cli> ${CMAKE_BINARY_DIR}/pictures)
set_tests_properties(window-remote PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(test_amounts tests/test_amounts.cpp)   # with the study on 300 calculated samples
target_link_libraries(test_amounts PRIVATE lm_core)
add_test(NAME amounts COMMAND test_amounts)

include(cmake/Install.cmake)
