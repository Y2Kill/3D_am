add_executable(am_gen_library main.cpp)
target_compile_definitions(am_gen_library PRIVATE AM_GEN_IMAGES=$<BOOL:${AM_WITH_IMAGES}>)
if(AM_WITH_IMAGES)
  find_package(Stb REQUIRED)
  target_include_directories(am_gen_library SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
  find_package(WebP CONFIG REQUIRED)
  add_executable(am_measure_catalog_session EXCLUDE_FROM_ALL ../measure_catalog_session.cpp)
  target_link_libraries(am_measure_catalog_session PRIVATE am::application WebP::webp)
  am_apply_defaults(am_measure_catalog_session)
endif()
target_link_libraries(am_gen_library PRIVATE am::services)
am_apply_defaults(am_gen_library)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(am_store_check store_check.cpp)
  target_link_libraries(am_store_check PRIVATE am::services)
  am_apply_defaults(am_store_check)
endif()
add_executable(am_measure_catalog_query ../measure_catalog_query.cpp)
target_link_libraries(am_measure_catalog_query PRIVATE am::services)
am_apply_defaults(am_measure_catalog_query)
add_executable(am_measure_import_plan EXCLUDE_FROM_ALL ../measure_import_plan.cpp)
target_link_libraries(am_measure_import_plan PRIVATE am::services)
am_apply_defaults(am_measure_import_plan)
add_executable(am_compare_import_plan EXCLUDE_FROM_ALL ../compare_import_plan.cpp)
target_link_libraries(am_compare_import_plan PRIVATE am::application)
am_apply_defaults(am_compare_import_plan)

target_sources(am_unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit/test_scale_open.cpp)
target_include_directories(am_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(am_unit_tests PRIVATE AM_PERF_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/perf/tests")

if(Python3_Interpreter_FOUND)
  add_test(NAME perf_gen_smoke
    COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/performance/test_gen_smoke.py
      --am $<TARGET_FILE:am_cli> --generator $<TARGET_FILE:am_gen_library>
      --root ${PROJECT_SOURCE_DIR}/.cache/perf/smoke --build-type ${CMAKE_BUILD_TYPE})
  set_tests_properties(perf_gen_smoke PROPERTIES LABELS "req:K-112")
  set(store_options)
  if(TARGET am_store_check)
    list(APPEND store_options --helper $<TARGET_FILE:am_store_check>)
  endif()
  add_test(NAME perf_library_transfer
    COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/performance/test_library_transfer.py
      --am $<TARGET_FILE:am_cli> --generator $<TARGET_FILE:am_gen_library> ${store_options}
      --root ${PROJECT_SOURCE_DIR}/.cache/perf/transfer/${CMAKE_SYSTEM_NAME})
  set_tests_properties(perf_library_transfer PROPERTIES LABELS "req:K-112")
  add_test(NAME perf_scale
    COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/performance/run_scale.py
      --am $<TARGET_FILE:am_cli> --generator $<TARGET_FILE:am_gen_library>
      --root ${PROJECT_SOURCE_DIR}/.cache/perf/scale --build-type ${CMAKE_BUILD_TYPE}
      --storage unspecified --output ${PROJECT_SOURCE_DIR}/.cache/perf/scale-result.json)
  set_tests_properties(perf_scale PROPERTIES LABELS "periodic;req:K-112")
endif()
