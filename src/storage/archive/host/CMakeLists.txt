find_package(7zip CONFIG REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

add_executable(am_archive_host main.cpp)
set_target_properties(am_archive_host PROPERTIES OUTPUT_NAME am-archive-host)
# Header-only use of the SDK. No load-time dependency: verify the adjacent
# engine's SHA before dlopen/LoadLibraryEx, including its constructors.
get_target_property(_sdk_headers 7zip::7zip INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(am_archive_host SYSTEM PRIVATE ${_sdk_headers})
target_compile_definitions(am_archive_host PRIVATE $<TARGET_PROPERTY:7zip::7zip,INTERFACE_COMPILE_DEFINITIONS>)
target_include_directories(am_archive_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>")
target_link_libraries(am_archive_host PRIVATE am::foundation OpenSSL::Crypto ${CMAKE_DL_LIBS})
if(WIN32)
  am_version_resource(am_archive_host)
  target_link_libraries(am_archive_host PRIVATE oleaut32 ole32)
endif()
am_apply_defaults(am_archive_host)

file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/stamp-$<CONFIG>.cmake"
  CONTENT "file(SHA256 \"$<TARGET_FILE:7zip::7zip>\" digest)\nfile(MAKE_DIRECTORY \"${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>\")\nfile(WRITE \"${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/engine_stamp.hpp\" \"#pragma once\\n#define AM_ENGINE_FILENAME \\\"$<TARGET_FILE_NAME:7zip::7zip>\\\"\\n#define AM_ENGINE_SHA256 \\\"\${digest}\\\"\\n\")\n")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/engine_stamp.hpp"
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_BINARY_DIR}/stamp-$<CONFIG>.cmake"
  DEPENDS "$<TARGET_FILE:7zip::7zip>" "${CMAKE_CURRENT_BINARY_DIR}/stamp-$<CONFIG>.cmake" VERBATIM)
target_sources(am_archive_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/engine_stamp.hpp")
add_custom_command(TARGET am_archive_host POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:7zip::7zip>" "$<TARGET_FILE_DIR:am_archive_host>/$<TARGET_FILE_NAME:7zip::7zip>"
  VERBATIM)
