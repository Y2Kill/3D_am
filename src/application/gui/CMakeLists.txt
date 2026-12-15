find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets LinguistTools
  PATHS "${AM_QT_ROOT}/lib/cmake/Qt6" NO_DEFAULT_PATH)
add_library(am_gui_window STATIC window.cpp window.hpp)
set_target_properties(am_gui_window PROPERTIES AUTOMOC ON)
target_include_directories(am_gui_window PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(am_gui_window PUBLIC Qt6::Widgets)
am_apply_defaults(am_gui_window)

add_executable(am-gui main.cpp)
target_link_libraries(am-gui PRIVATE am_gui_window am::application)
am_apply_defaults(am-gui)
if(AM_WITH_CONTAINER)
  target_compile_definitions(am-gui PRIVATE AM_GUI_CONTAINER)
endif()
if(WIN32)
  target_sources(am-gui PRIVATE "${PROJECT_SOURCE_DIR}/src/application/common/am.manifest")
endif()
qt_add_translations(TARGETS am-gui SOURCE_TARGETS am_gui_window
  TS_FILES i18n/am_gui_en.ts RESOURCE_PREFIX /i18n)
