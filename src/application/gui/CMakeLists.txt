find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets LinguistTools
  PATHS "${AM_QT_ROOT}/lib/cmake/Qt6" NO_DEFAULT_PATH)
add_library(am_gui_window STATIC window.cpp window.hpp)
set_target_properties(am_gui_window PROPERTIES AUTOMOC ON)
# Ninja can reuse stale moc output when only a preset option changes.
if(NOT AM_WITH_RENDER3D)
  set_property(TARGET am_gui_window PROPERTY AUTOGEN_BUILD_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/am_gui_window_no3d_autogen")
endif()
target_include_directories(am_gui_window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(am_gui_window PUBLIC Qt6::Widgets)
am_apply_defaults(am_gui_window)

add_executable(am-gui main.cpp)
target_sources(am_gui_window PRIVATE icons.cpp icons.hpp)
set(icon_dir "${PROJECT_SOURCE_DIR}/packaging/icons")
foreach(size 16 20 24 32 40 48 64 256)
  list(APPEND app_icons "${icon_dir}/am-${size}.png")
endforeach()
qt_add_resources(am-gui app_icons PREFIX "/icons" BASE "${icon_dir}" FILES ${app_icons})
# Source edits invalidate the consumer. Only the offline generator writes the checked-in assets.
file(GLOB lucide_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/third_party/lucide/1.98.0/icons/*.svg")
set_source_files_properties(icons.cpp PROPERTIES OBJECT_DEPENDS "${lucide_sources};${icon_dir}/am.svg")
# Run also on documentation-only builds. Keep developer notes out of the guide.
set(guide_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/help")
add_custom_target(am_gui_help
  COMMAND "${CMAKE_COMMAND}" "-Ddest=${guide_dir}" -P "${CMAKE_CURRENT_SOURCE_DIR}/copy_help.cmake"
  VERBATIM)
add_dependencies(am-gui am_gui_help)
if(TARGET am_archive_host)
  add_dependencies(am-gui am_archive_host)
endif()
target_link_libraries(am-gui PRIVATE am_gui_window am::application)
am_apply_defaults(am-gui)
if(AM_WITH_CONTAINER)
  target_sources(am_gui_window PRIVATE window_rules.cpp window_rules.hpp commands.cpp diagnostics.cpp translations.cpp translations.hpp help.cpp help.hpp settings.cpp session.cpp session.hpp
    search.hpp search.cpp query_builder.cpp job_updates.hpp job_updates.cpp job_center.hpp job_center.cpp job_rows.cpp
    libraries.cpp connections.hpp connections.cpp new_library.cpp application_search.cpp
    folder_picker.cpp folder_picker.hpp separate_window.cpp separate_window.hpp import_dialog.cpp import_dialog.hpp import_review.cpp import_review.hpp
    restore_dialog.cpp restore_dialog.hpp
    backup_dialog.cpp backup_dialog.hpp
    tag_manager.cpp tag_manager.hpp
    draft_queue.cpp draft_queue.hpp bulk_controller.cpp bulk_controller.hpp edit_dialog.cpp source_input.cpp source_input.hpp details_editor.cpp editor_window.cpp
    file_actions.cpp file_actions.hpp new_asset.cpp inspector.cpp inspector.hpp asset_model.cpp asset_model.hpp catalog.cpp catalog.hpp)
  target_link_libraries(am_gui_window PUBLIC am::application am::automation)
  if(WIN32)
    target_link_libraries(am_gui_window PRIVATE ole32 uuid shell32 advapi32 shlwapi)
  endif()
  target_sources(am_gui_window PRIVATE application_launch.cpp applications.cpp applications.hpp)
  target_sources(am_gui_window PRIVATE working_copies.cpp working_copies.hpp copy_actions.cpp file_drag.cpp file_drag.hpp)
  target_compile_definitions(am_gui_window PUBLIC AM_GUI_CONTAINER)
  if(AM_WITH_RENDER3D)
    find_package(Qt6 6.8 REQUIRED COMPONENTS OpenGL)
    target_sources(am_gui_window PRIVATE model_renderer.cpp model_view.cpp model_view.hpp model_panel.cpp model_panel.hpp)
    target_link_libraries(am_gui_window PRIVATE Qt6::OpenGL)
    if(AM_BUILD_TESTS)
      set_source_files_properties(model_renderer.cpp PROPERTIES COMPILE_DEFINITIONS AM_RENDER_TESTS)
    endif()
  endif()
  if(AM_BUILD_TESTS)
    target_compile_definitions(am_gui_window PRIVATE AM_HELP_TESTING)
    target_compile_definitions(am-gui PRIVATE AM_GUI_TESTING)
    add_executable(am_measure_catalog_window EXCLUDE_FROM_ALL main.cpp measure.cpp)
    target_link_libraries(am_measure_catalog_window PRIVATE am_gui_window am::application)
    target_compile_definitions(am_measure_catalog_window PRIVATE AM_GUI_MEASURE)
    am_apply_defaults(am_measure_catalog_window)
    if(WIN32)
      set_target_properties(am_measure_catalog_window PROPERTIES WIN32_EXECUTABLE ON)
      target_sources(am_measure_catalog_window PRIVATE "${PROJECT_SOURCE_DIR}/src/application/common/am.manifest")
    endif()
  endif()
endif()
if(WIN32)
  am_version_resource(am-gui)
  set_target_properties(am-gui PROPERTIES WIN32_EXECUTABLE ON)
  target_sources(am-gui PRIVATE "${PROJECT_SOURCE_DIR}/src/application/common/am.manifest")
endif()
qt_add_translations(TARGETS am-gui SOURCE_TARGETS am_gui_window am-gui
  SOURCES i18n/messages_catalog.cpp
  TS_FILES i18n/am_gui_en.ts RESOURCE_PREFIX /i18n)
