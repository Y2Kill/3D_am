cmake_minimum_required(VERSION 3.28)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json" am_manifest)
string(JSON AM_APP_VERSION GET "${am_manifest}" version-semver)
if(NOT AM_APP_VERSION MATCHES "^(([0-9]+)[.]([0-9]+)[.]([0-9]+))(-beta[.]([0-9]+))?$")
  message(FATAL_ERROR "Expected major.minor.patch or major.minor.patch-beta.number")
endif()
set(am_numeric_version "${CMAKE_MATCH_1}")
set(am_revision 0)
set(AM_FILE_FLAGS 0)
if(CMAKE_MATCH_5)
  set(am_revision "${CMAKE_MATCH_6}")
  set(AM_FILE_FLAGS VS_FF_PRERELEASE)
endif()
set(AM_FILE_VERSION "${CMAKE_MATCH_2},${CMAKE_MATCH_3},${CMAKE_MATCH_4},${am_revision}")
# The vcpkg toolchain resolves manifest features during project().
if(AM_WITH_RENDER3D)
  list(APPEND VCPKG_MANIFEST_FEATURES render3d)
endif()
project(am
  VERSION ${am_numeric_version}
  DESCRIPTION "Catalog and manager for 3D/2D printing, CNC and laser resources"
  LANGUAGES C CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/vcpkg.json")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)   # ADR-0001: no C++20 modules
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake/modules)
include(AmOptions)
include(AmWarnings)
include(AmModule)

if(WIN32)
  enable_language(RC)
  function(am_version_resource target)
    get_target_property(AM_PROGRAM ${target} OUTPUT_NAME)
    if(NOT AM_PROGRAM)
      set(AM_PROGRAM "${target}")
    endif()
    set(AM_ICON_RESOURCE "")
    set(icon_input "")
    if(target STREQUAL "am-gui")
      set(icon_input "${PROJECT_SOURCE_DIR}/packaging/icons/am.ico")
      set(AM_ICON_RESOURCE "1 ICON \"${icon_input}\"")
    endif()
    set(rc "${PROJECT_BINARY_DIR}/${target}.rc")
    configure_file("${PROJECT_SOURCE_DIR}/packaging/windows/version.rc.in" "${rc}" @ONLY)
    if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
      # This resource has no headers. Track inputs explicitly because
      # cmcldeps can lose localized /showIncludes output for RC files.
      set(res "${rc}.res")
      add_custom_command(OUTPUT "${res}" COMMAND "${CMAKE_RC_COMPILER}" /fo "${res}" "${rc}"
        DEPENDS "${rc}" ${icon_input} VERBATIM)
      set_source_files_properties("${res}" PROPERTIES EXTERNAL_OBJECT TRUE)
      target_sources(${target} PRIVATE "${res}")
    else()
      if(icon_input)
        set_source_files_properties("${rc}" PROPERTIES OBJECT_DEPENDS "${icon_input}")
      endif()
      target_sources(${target} PRIVATE "${rc}")
    endif()
  endfunction()
endif()

# ---------------------------------------------------------------------------
# Architecture levels (ADR-0024, spec §12.1, §12.6). One CMake target per level.
# Order below follows the allowed dependency direction; cycles are forbidden
# and checked by tools/arch_check (also registered as a test).
# ---------------------------------------------------------------------------
add_subdirectory(src/foundation)      # am_foundation: no third-party deps
add_subdirectory(src/contracts)       # am_contracts: narrow interfaces (header-only)
add_subdirectory(src/domain)          # am_domain: asset model, manifest (M1)
add_subdirectory(src/jobs)            # am_jobs: job infrastructure (M3)
add_subdirectory(src/storage)         # am_storage: own ZIP, input archives, repository, DB
add_subdirectory(src/processing)      # am_processing: format handlers, analyzers, converters
add_subdirectory(src/services)        # am_services: import/analyze, export, catalog, search…
add_subdirectory(src/automation)      # am_automation: command registry, scenarios
add_subdirectory(src/plugin_runtime)  # am_plugin_runtime: plugin discovery/loading
if(AM_WITH_AI)
  add_subdirectory(src/ai)            # am_ai: optional, absent from minimal builds
endif()
add_subdirectory(src/application)     # am_application facade + cli/gui executables

if(AM_BUILD_TESTS)
  enable_testing()
  # CTest reads this before discovery and before descending into test directories.
  set(state_dir "${CMAKE_BINARY_DIR}/test-state")
  file(WRITE "${CMAKE_BINARY_DIR}/test-state.cmake"
    "set(ENV{LOCALAPPDATA} [[${state_dir}]])\n"
    "set(ENV{XDG_STATE_HOME} [[${state_dir}]])\n"
    "unset(ENV{AM_LOG_DIR})\n"
    "unset(ENV{AM_LOG_LEVEL})\n")
  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${CMAKE_BINARY_DIR}/test-state.cmake")
  add_subdirectory(tests)
endif()

message(STATUS "am ${AM_APP_VERSION}: tests=${AM_BUILD_TESTS} cli=${AM_BUILD_CLI} gui=${AM_BUILD_GUI} "
               "container=${AM_WITH_CONTAINER} render3d=${AM_WITH_RENDER3D} ai=${AM_WITH_AI}")
