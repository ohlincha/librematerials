# The program cores LibreMaterials links, compiled from the sibling repositories' own src/core (one source:
# a fix there reaches both programs). The versions are pinned in cmake/sisters.txt. Paths can be overridden.
#
# Each block mirrors the add_library() line of that program's CMakeLists.txt. Each
# program moves that line into src/core/CMakeLists.txt, and this file becomes add_subdirectory() calls.
set(LIBREXRD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../librexrd" CACHE PATH "LibreXRD source tree")
set(LIBREXPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../librexps" CACHE PATH "LibreXPS source tree")
set(LIBREIR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libreir" CACHE PATH "LibreIR source tree")
set(LIBRERAMAN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libreraman" CACHE PATH "LibreRaman repository (its C++ is in cpp/)")
set(LIBRETHERMAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../librethermal" CACHE PATH "LibreThermal source tree")

set(LIBREECHEM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libreechem" CACHE PATH "LibreEchem/LibreCycler source tree")
set(LIBREEDS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libreeds" CACHE PATH "LibreEDS source tree")

include(${CMAKE_CURRENT_LIST_DIR}/sisters.cmake)   # are they the versions this was tested with?

# a core that writes its program's version into its reports
function(sister_version target name)
  file(STRINGS ${LIBRE${name}_DIR}/CMakeLists.txt _p REGEX "^project\\(")
  string(REGEX MATCH "VERSION ([0-9.]+)" _v "${_p}")
  target_compile_definitions(${target} PRIVATE LIBRE${name}_VERSION="${CMAKE_MATCH_1}")
endfunction()

foreach(dir LIBREXRD_DIR LIBREXPS_DIR LIBREIR_DIR LIBRETHERMAL_DIR LIBREECHEM_DIR LIBREEDS_DIR)
  if(NOT EXISTS "${${dir}}/src/core")
    message(FATAL_ERROR "${dir}=${${dir}} has no src/core: check out the repository next to librematerials or set -D${dir}=...")
  endif()
endforeach()
if(NOT EXISTS "${LIBRERAMAN_DIR}/cpp/src/core")
  message(FATAL_ERROR "LIBRERAMAN_DIR=${LIBRERAMAN_DIR} has no cpp/src/core: check out the repository next to librematerials or set -DLIBRERAMAN_DIR=...")
endif()

# LibreXRD: scan readers, peaks, phases, report (+ the built-in COD structures as a Qt resource)
file(GLOB XRD_CORE_SOURCES CONFIGURE_DEPENDS ${LIBREXRD_DIR}/src/core/*.cpp ${LIBREXRD_DIR}/src/core/*.h)
add_library(xrd_core STATIC ${XRD_CORE_SOURCES} ${LIBREXRD_DIR}/resources/phases.qrc)
target_include_directories(xrd_core PUBLIC ${LIBREXRD_DIR}/src)
target_link_libraries(xrd_core PUBLIC Qt6::Core)
sister_version(xrd_core XRD)

# LibreXPS: fit-export readers, checks, species
file(GLOB XPS_CORE_SOURCES CONFIGURE_DEPENDS ${LIBREXPS_DIR}/src/core/*.cpp ${LIBREXPS_DIR}/src/core/*.h)
add_library(xps_core STATIC ${XPS_CORE_SOURCES})
target_include_directories(xps_core PUBLIC ${LIBREXPS_DIR}/src)
target_link_libraries(xps_core PUBLIC Qt6::Core)
sister_version(xps_core XPS)

# LibreIR: its analysis files only (spectrum files, FT, baseline, processing and peaks); the bench drivers stay out
set(IR_ANALYSIS spectrum ft specfile baseline processing)
set(IR_CORE_SOURCES)
foreach(f ${IR_ANALYSIS})
  list(APPEND IR_CORE_SOURCES ${LIBREIR_DIR}/src/core/${f}.cpp ${LIBREIR_DIR}/src/core/${f}.h)
endforeach()
add_library(ir_analysis STATIC ${IR_CORE_SOURCES})
target_include_directories(ir_analysis PUBLIC ${LIBREIR_DIR}/src)
target_link_libraries(ir_analysis PUBLIC Qt6::Core)
sister_version(ir_analysis IR)

# LibreRaman: its analysis files only (spectrum files: CSV/TXT, SPC, JCAMP-DX, two-column text; baseline and
# processing; peak picking and fitting; carbon D/G). Its instrument drivers, SerialPort, Network and Sql stay out,
# and so does its resource file (core.qrc): nothing here needs it. processing takes the mean of the frames from
# instrument.cpp, the interface all its drivers share, and that needs the wavenumber calibration: files and arithmetic
# with Qt Core only, no device. Needs Eigen, as LibreRaman does.
find_package(Eigen3 REQUIRED NO_MODULE)
set(RAMAN_ANALYSIS spectrum fileio processing response peaks carbon instrument calibrate calibration calibstore standards)
set(RAMAN_CORE_SOURCES ${LIBRERAMAN_DIR}/cpp/src/core/errors.h ${LIBRERAMAN_DIR}/cpp/src/core/pyformat.h)
foreach(f ${RAMAN_ANALYSIS})
  list(APPEND RAMAN_CORE_SOURCES ${LIBRERAMAN_DIR}/cpp/src/core/${f}.cpp)
  if(EXISTS ${LIBRERAMAN_DIR}/cpp/src/core/${f}.h)
    list(APPEND RAMAN_CORE_SOURCES ${LIBRERAMAN_DIR}/cpp/src/core/${f}.h)
  endif()
endforeach()
add_library(raman_analysis STATIC ${RAMAN_CORE_SOURCES})
target_include_directories(raman_analysis PUBLIC ${LIBRERAMAN_DIR}/cpp/src)
target_link_libraries(raman_analysis PUBLIC Qt6::Core Eigen3::Eigen)
if(MSVC)
  target_compile_definitions(raman_analysis PRIVATE _USE_MATH_DEFINES)
endif()

# LibreThermal: its whole core (text and run-file readers, TGA steps, DSC peaks, checks, simulator): Qt Core only,
# made to be linked here
file(GLOB THERMAL_CORE_SOURCES CONFIGURE_DEPENDS ${LIBRETHERMAL_DIR}/src/core/*.cpp ${LIBRETHERMAL_DIR}/src/core/*.h)
add_library(thermal_core STATIC ${THERMAL_CORE_SOURCES})
target_include_directories(thermal_core PUBLIC ${LIBRETHERMAL_DIR}/src)
target_link_libraries(thermal_core PUBLIC Qt6::Core)
sister_version(thermal_core THERMAL)
if(MSVC)
  target_compile_definitions(thermal_core PRIVATE _USE_MATH_DEFINES)
endif()

# LibreEchem/LibreCycler: the battery-cycler files and the cycling analysis. The whole core is compiled (one static
# library, Qt Core only); the linker takes only what cyclelink.cpp uses, so no instrument driver ends up in here.
file(GLOB ECHEM_CORE_SOURCES CONFIGURE_DEPENDS ${LIBREECHEM_DIR}/src/core/*.cpp ${LIBREECHEM_DIR}/src/core/*.h)
add_library(echem_core STATIC ${ECHEM_CORE_SOURCES})
target_include_directories(echem_core PUBLIC ${LIBREECHEM_DIR}/src)
target_link_libraries(echem_core PUBLIC Qt6::Core)
if(WIN32)
  target_link_libraries(echem_core PUBLIC setupapi iphlpapi advapi32)
elseif(UNIX)
  target_link_libraries(echem_core PUBLIC ${CMAKE_DL_LIBS})
endif()

# LibreEDS: AZtec projects and EMSA spectra
add_library(eds_core STATIC ${LIBREEDS_DIR}/src/core/aztec.cpp ${LIBREEDS_DIR}/src/core/aztec.h)
target_include_directories(eds_core PUBLIC ${LIBREEDS_DIR}/src)
target_link_libraries(eds_core PUBLIC Qt6::Core)
