# Processing level (modules 14, 15, 17 handlers): built-in lightweight format
# handlers, analyzers, converters, renderers. Every handler declares capabilities
# (spec §12.5.5). Heavy adapters (Assimp, lib3mf, OCCT) are plugins/ or optional.
am_add_module(processing
  SOURCES formats/stl_probe.cpp image/image.cpp
  DEPENDS am::foundation am::contracts am::domain
  FORBID storage services automation gui)
if(AM_WITH_RENDER3D)
  find_package(expat 2.9 CONFIG REQUIRED)
  target_link_libraries(am_processing PRIVATE expat::expat)
  target_sources(am_processing PRIVATE geometry/three_mf.cpp)
  target_sources(am_processing PRIVATE geometry/model.cpp geometry/mesh_reader.cpp geometry/obj.cpp geometry/ply.cpp geometry/stl.cpp geometry/camera.cpp)
endif()
target_compile_definitions(am_processing PRIVATE AM_IMAGES_ENABLED=$<BOOL:${AM_WITH_IMAGES}>)
set_source_files_properties(image/image.cpp PROPERTIES COMPILE_OPTIONS
  "$<$<CXX_COMPILER_ID:MSVC>:/fp:strict>;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-ffp-contract=off>")
if(AM_WITH_IMAGES)
  if(AM_WITH_CONTAINER)
    find_package(zlib-ng CONFIG REQUIRED)
    target_link_libraries(am_processing PRIVATE zlib-ng::zlib)
    target_sources(am_processing PRIVATE image/project.cpp)
    target_compile_definitions(am_processing PRIVATE AM_PROJECT_PICTURES)
  endif()
  find_package(Stb REQUIRED)
  find_package(WebP CONFIG REQUIRED)
  target_include_directories(am_processing SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
  target_link_libraries(am_processing PRIVATE WebP::webp)
endif()
