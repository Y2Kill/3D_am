find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Test)
add_executable(am_gui_tests test_gui.cpp)
set_target_properties(am_gui_tests PROPERTIES AUTOMOC ON)
target_link_libraries(am_gui_tests PRIVATE am_gui_window Qt6::Test)
am_apply_defaults(am_gui_tests)

set(gui_root "${PROJECT_SOURCE_DIR}/.cache/t070")
set(shell_root "${PROJECT_SOURCE_DIR}/.cache/t088")
file(MAKE_DIRECTORY "${gui_root}" "${shell_root}")
set(gui_environment "AM_GUI_TEST_ROOT=${gui_root}" "QT_QPA_PLATFORM=offscreen" "AM_GUI_EXE=$<TARGET_FILE:am-gui>"
    "AM_SHELL_SHOTS=${shell_root}"
    "AM_GUI_SCREENSHOT=${PROJECT_SOURCE_DIR}/.cache/t066/window.png")
set(gui_cases windowLayout selftest)
if(TARGET am_cli)
  list(APPEND gui_cases version)
  list(APPEND gui_environment "AM_CLI_EXE=$<TARGET_FILE:am_cli>")
endif()
foreach(gui_case IN LISTS gui_cases)
  add_test(NAME gui_${gui_case} COMMAND am_gui_tests ${gui_case})
  set_tests_properties(gui_${gui_case} PROPERTIES LABELS "gui;req:K-85"
    ENVIRONMENT "${gui_environment};QT_PLUGIN_PATH=${AM_QT_ROOT}/plugins")
  if(WIN32)
    set_property(TEST gui_${gui_case} PROPERTY ENVIRONMENT_MODIFICATION
      "PATH=path_list_prepend:${AM_QT_ROOT}/bin")
  endif()
endforeach()
find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
if(WIN32)
  add_test(NAME gui_windowsOutput COMMAND "${Python3_EXECUTABLE}" -I -B
    "${CMAKE_CURRENT_SOURCE_DIR}/check_windows_output.py" "$<TARGET_FILE:am-gui>" "${shell_root}"
    "$<BOOL:${AM_WITH_CONTAINER}>")
  set_tests_properties(gui_windowsOutput PROPERTIES LABELS "gui;req:K-85"
    ENVIRONMENT "${gui_environment};QT_PLUGIN_PATH=${AM_QT_ROOT}/plugins"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${AM_QT_ROOT}/bin")
endif()
add_test(NAME gui_qt_lock COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/test_fetch.py")
set_tests_properties(gui_qt_lock PROPERTIES LABELS "gui;req:K-85")

if(AM_WITH_CONTAINER)
  set(gui_lupdate "${AM_QT_ROOT}/bin/lupdate${CMAKE_EXECUTABLE_SUFFIX}")
  execute_process(COMMAND "${gui_lupdate}" -version RESULT_VARIABLE probe
                  OUTPUT_QUIET ERROR_QUIET TIMEOUT 15)
  if(probe STREQUAL "0")
    message(STATUS "K-134 lupdate check: enabled")
    add_test(NAME gui_lupdate COMMAND "${Python3_EXECUTABLE}" -I -B
      "${CMAKE_CURRENT_SOURCE_DIR}/check_translations.py" "${gui_lupdate}" "${gui_root}")
    set_tests_properties(gui_lupdate PROPERTIES LABELS "gui;lupdate;req:K-134")
  else()
    message(STATUS "K-134 lupdate check: disabled (lupdate -version: ${probe})")
  endif()
endif()

if(AM_WITH_CONTAINER)
  target_sources(am_gui_tests PRIVATE library_fixture.cpp)
  function(shell_test name requirements)
    add_test(NAME gui_${name} COMMAND am_gui_tests ${ARGN} ${name})
    set_tests_properties(gui_${name} PROPERTIES LABELS "gui;${requirements}"
      ENVIRONMENT "${gui_environment};QT_PLUGIN_PATH=${AM_QT_ROOT}/plugins")
    if(WIN32)
      set_property(TEST gui_${name} PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${AM_QT_ROOT}/bin")
    endif()
  endfunction()
  foreach(name IN ITEMS registry shortcuts workspaces windowGeometry theme contextMenus viewMenu settingsDialog)
    shell_test(${name} "req:K-67;req:ADR-0044")
  endforeach()
  if(WIN32)
    shell_test(windowsTheme "req:K-67;req:ADR-0044" -platform windows)
  endif()
  foreach(name IN ITEMS portable settingsFiles)
    shell_test(${name} "req:ADR-0022")
  endforeach()
  if(TARGET am_cli)
    foreach(name IN ITEMS library safeMode writerOwner decisions)
      shell_test(${name} "req:K-68;req:ADR-0044")
    endforeach()
  endif()
endif()
