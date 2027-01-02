if(AM_BUILD_GUI)
  add_subdirectory(gui)
endif()

# A8-010: use the manifest baseline in packaged builds and the cached release in min.
if(AM_WITH_CONTAINER AND DEFINED VCPKG_TARGET_TRIPLET)
  find_package(GTest 1.18.0 EXACT CONFIG REQUIRED)
else()
  find_package(GTest 1.17.0 EXACT CONFIG QUIET)
endif()
if(NOT GTest_FOUND)
  if(NOT AM_FETCH_GTEST)
    message(FATAL_ERROR "AM_BUILD_TESTS requires GoogleTest when AM_FETCH_GTEST=OFF")
  endif()
  include(FetchContent)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(googletest)
endif()

include(GoogleTest)

# Reproducible builds can remap __FILE__; scratch ownership needs the real root.
add_compile_definitions(AM_TEST_SCRATCH_PROJECT="${PROJECT_SOURCE_DIR}")

add_executable(am_unit_tests
  unit/test_error.cpp
  unit/test_uuid.cpp
  unit/test_text_encoding.cpp
  unit/test_archive_encoding.cpp
  unit/test_signature.cpp
  unit/test_file_types.cpp
  unit/test_paths.cpp
  unit/test_unicode.cpp
  unit/test_json_text.cpp
  unit/test_exclusion.cpp
  unit/test_volumes.cpp
  unit/test_image.cpp
  unit/test_command_registry.cpp
  unit/test_plugin_abi.cpp)
target_sources(am_unit_tests PRIVATE unit/test_jobs.cpp unit/test_log.cpp unit/test_export_policy.cpp)
target_sources(am_unit_tests PRIVATE unit/test_archive_host.cpp)
target_compile_definitions(am_unit_tests PRIVATE
  AM_CODEPAGE_INPUT="${PROJECT_SOURCE_DIR}/third_party/unicode/mappings-2.01"
  AM_IMAGE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/images"
  AM_ENCODING_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/name_encoding")
add_executable(am_archive_host_fake integration/archive_host_fake.cpp)
target_link_libraries(am_archive_host_fake PRIVATE am::foundation)
am_apply_defaults(am_archive_host_fake)
add_dependencies(am_unit_tests am_archive_host_fake)
target_compile_definitions(am_unit_tests PRIVATE
  AM_ARCHIVE_FAKE_PATH="$<TARGET_FILE:am_archive_host_fake>"
  AM_ARCHIVE_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/archive-client-tests/${CMAKE_SYSTEM_NAME}")
if(AM_WITH_ARCHIVE_HOST)
  target_sources(am_unit_tests PRIVATE unit/test_archive_engine.cpp)
  if(AM_WITH_CONTAINER)
    target_sources(am_unit_tests PRIVATE unit/test_archive_input.cpp unit/test_import_archive.cpp)
  endif()
  target_compile_definitions(am_unit_tests PRIVATE AM_ARCHIVE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/archives")
  add_dependencies(am_unit_tests am_archive_host)
endif()
target_compile_definitions(am_unit_tests PRIVATE AM_LOG_RECORD_ROOT="${PROJECT_SOURCE_DIR}/.cache/log-record-tests")
target_link_libraries(am_unit_tests PRIVATE am::application GTest::gtest_main)
if(AM_WITH_RENDER3D)
  # The GUI build runs only the gui label and does not build the full unit suite.
  add_executable(am_model_tests unit/test_stl_probe.cpp unit/test_stl_mesh.cpp unit/test_ply_mesh.cpp unit/test_obj_mesh.cpp unit/test_camera.cpp)
  target_sources(am_model_tests PRIVATE unit/test_three_mf.cpp)
  target_link_libraries(am_model_tests PRIVATE am::application GTest::gtest_main)
  am_apply_defaults(am_model_tests)
  if(AM_WITH_CONTAINER)
    target_sources(am_model_tests PRIVATE unit/test_model_session.cpp)
    if(AM_WITH_IMAGES)
      target_compile_definitions(am_model_tests PRIVATE AM_TEST_MODEL_IMAGES)
    endif()
    target_compile_definitions(am_model_tests PRIVATE AM_MODEL_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/t123/session")
  endif()
  if(TARGET am_gui_tests)
    add_dependencies(am_gui_tests am_model_tests)
  endif()
  gtest_discover_tests(am_model_tests DISCOVERY_MODE PRE_TEST
    PROPERTIES LABELS gui XML_OUTPUT_DIR "${PROJECT_BINARY_DIR}/gtest-xml")
else()
  target_sources(am_unit_tests PRIVATE unit/test_stl_probe.cpp)
endif()
target_sources(am_unit_tests PRIVATE unit/test_node_info.cpp)
target_compile_definitions(am_unit_tests PRIVATE AM_NODE_INFO_ROOT="${PROJECT_SOURCE_DIR}/.cache/node-info-tests")
target_compile_definitions(am_unit_tests PRIVATE
  AM_UNICODE_DATA_DIR="${PROJECT_SOURCE_DIR}/third_party/unicode/17.0.0")
if(AM_WITH_CONTAINER)
  target_sources(am_unit_tests PRIVATE unit/test_analyze.cpp unit/test_match.cpp unit/test_lookup.cpp)
  target_sources(am_unit_tests PRIVATE unit/test_multi_library.cpp unit/test_catalog_query.cpp unit/test_catalog_session.cpp)
  add_executable(am_catalog_session_helper unit/catalog_session_helper.cpp)
  target_link_libraries(am_catalog_session_helper PRIVATE am::application)
  am_apply_defaults(am_catalog_session_helper)
  target_sources(am_unit_tests PRIVATE unit/test_metadata_repository.cpp unit/test_metadata_service.cpp
    unit/test_metadata_userdata.cpp unit/test_metadata_bulk.cpp unit/test_window_owner.cpp)
  target_compile_definitions(am_unit_tests PRIVATE AM_QUERY_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/catalog-query/${CMAKE_SYSTEM_NAME}")
  if(AM_WITH_IMAGES)
    if(AM_WITH_RENDER3D)
      target_sources(am_model_tests PRIVATE unit/test_project_picture.cpp)
    else()
      target_sources(am_unit_tests PRIVATE unit/test_project_picture.cpp)
    endif()
    target_sources(am_unit_tests PRIVATE unit/test_image_features.cpp unit/test_catalog_thumbnails.cpp)
  endif()
  add_executable(am_image_fixture_helper unit/image_fixture_helper.cpp unit/zip_builder.cpp)
  target_link_libraries(am_image_fixture_helper PRIVATE am::application ZLIB::ZLIB)
  target_compile_definitions(am_image_fixture_helper PRIVATE AM_IMAGE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/images")
  am_apply_defaults(am_image_fixture_helper)
  add_executable(am_lookup_fixture_helper unit/lookup_fixture_helper.cpp unit/zip_builder.cpp)
  target_link_libraries(am_lookup_fixture_helper PRIVATE am::application ZLIB::ZLIB)
  am_apply_defaults(am_lookup_fixture_helper)
  target_compile_definitions(am_unit_tests PRIVATE
    AM_ANALYSIS_ROOT="${PROJECT_SOURCE_DIR}/.cache/analysis-tests"
    AM_ANALYSIS_REPORTS="${PROJECT_SOURCE_DIR}/.cache/analysis-reports"
    AM_ANALYSIS_SCHEMA="${PROJECT_SOURCE_DIR}/schemas/analysis.v1.schema.json")
  target_sources(am_unit_tests PRIVATE unit/test_backup_database.cpp unit/test_backup.cpp)
  target_sources(am_unit_tests PRIVATE unit/test_backup_manifest.cpp unit/test_backup_restore_assets.cpp unit/test_backup_restore_userdata.cpp unit/test_backup_merge_stream.cpp)
  target_sources(am_unit_tests PRIVATE unit/test_backup_schedule.cpp unit/test_backup_epoch.cpp unit/test_sqlite_busy.cpp)
  target_compile_definitions(am_unit_tests PRIVATE
    AM_BACKUP_SCHEMA="${PROJECT_SOURCE_DIR}/schemas/backup.v1.schema.json"
    AM_BACKUP_EXAMPLE="${PROJECT_SOURCE_DIR}/schemas/examples/backup.v1.example.json")
  target_sources(am_unit_tests PRIVATE unit/test_asset_files.cpp unit/test_open_copy.cpp)
  set_property(SOURCE unit/test_asset_files.cpp unit/test_open_copy.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS AM_COPY_ROOT="${PROJECT_SOURCE_DIR}/.cache/open-copy-tests/tests")
  target_sources(am_unit_tests PRIVATE unit/test_fault_sqlite.cpp unit/test_fault_state.cpp unit/test_fault_space.cpp unit/test_fault_pipeline.cpp unit/test_writer_owner.cpp)
  target_compile_definitions(am_unit_tests PRIVATE AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/fault-tests")
  add_executable(am_copy_process unit/open_copy_process.cpp)
  target_link_libraries(am_copy_process PRIVATE am::application)
  target_compile_definitions(am_copy_process PRIVATE AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/open-copy-tests/tests")
  am_apply_defaults(am_copy_process)
  add_executable(am_fault_process_helper unit/fault_process_helper.cpp unit/zip_builder.cpp)
  target_link_libraries(am_fault_process_helper PRIVATE am::application ZLIB::ZLIB unofficial::sqlite3::sqlite3)
  target_compile_definitions(am_fault_process_helper PRIVATE
    AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/fault-tests"
    AM_GOLDEN_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/golden")
  am_apply_defaults(am_fault_process_helper)
  add_executable(am_writer_process_helper unit/writer_process_helper.cpp)
  target_link_libraries(am_writer_process_helper PRIVATE am::application)
  target_compile_definitions(am_writer_process_helper PRIVATE AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/fault-tests")
  am_apply_defaults(am_writer_process_helper)
  add_executable(am_backup_process_helper unit/backup_process_helper.cpp unit/zip_builder.cpp)
  target_link_libraries(am_backup_process_helper PRIVATE am::application ZLIB::ZLIB)
  target_compile_definitions(am_backup_process_helper PRIVATE AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/backup-process")
  am_apply_defaults(am_backup_process_helper)
  add_executable(am_small_volume_tests unit/test_small_volume.cpp)
  target_link_libraries(am_small_volume_tests PRIVATE am::application GTest::gtest_main)
  target_compile_definitions(am_small_volume_tests PRIVATE AM_FAULT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/fault-tests")
  am_apply_defaults(am_small_volume_tests)
  if(WIN32)
    target_sources(am_fault_process_helper PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
    target_sources(am_writer_process_helper PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
    target_sources(am_backup_process_helper PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
    target_sources(am_small_volume_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
  endif()
  target_sources(am_unit_tests PRIVATE unit/test_export_selection.cpp)
  target_sources(am_unit_tests PRIVATE unit/test_export.cpp)
  target_compile_definitions(am_unit_tests PRIVATE AM_EXPORT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/export-tests")
  if(TARGET am_cli)
    find_package(CLI11 CONFIG REQUIRED)
    add_executable(am_diag_export_test_driver ${PROJECT_SOURCE_DIR}/src/application/cli/main.cpp
      ${PROJECT_SOURCE_DIR}/src/application/cli/file_commands.cpp
      ${PROJECT_SOURCE_DIR}/src/application/cli/metadata_commands.cpp cli/diagnostic_node_data_hook.cpp)
    target_link_libraries(am_diag_export_test_driver PRIVATE am::application am::foundation CLI11::CLI11)
    target_compile_definitions(am_diag_export_test_driver PRIVATE AM_DIAGNOSTIC_CLI_TEST_HOOK=1)
    am_apply_defaults(am_diag_export_test_driver)
    if(WIN32)
      target_sources(am_diag_export_test_driver PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
    endif()
  endif()
  target_sources(am_unit_tests PRIVATE unit/test_import_scan.cpp unit/test_import_folders.cpp unit/test_import_plan.cpp unit/test_import_plan_view.cpp unit/test_import_run.cpp unit/test_import_zip.cpp unit/test_project_3mf.cpp)
  target_compile_definitions(am_unit_tests PRIVATE AM_IMPORT_SCAN_ROOT="${PROJECT_SOURCE_DIR}/.cache/import-scan-tests" AM_IMPORT_PLAN_CASES="${PROJECT_SOURCE_DIR}/.cache/import-plan-cases")
  target_sources(am_unit_tests PRIVATE unit/test_logging_services.cpp)
  add_executable(am_log_crash_helper integration/log_crash_helper.cpp)
  target_link_libraries(am_log_crash_helper PRIVATE am::application)
  am_apply_defaults(am_log_crash_helper)
  if(WIN32)
    target_sources(am_log_crash_helper PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
  endif()
  add_dependencies(am_unit_tests am_log_crash_helper)
  target_compile_definitions(am_unit_tests PRIVATE AM_LOG_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/log-service-tests" AM_DIAG_CASE_ROOT="${PROJECT_SOURCE_DIR}/.cache/diag-export-cases")
  if(WIN32)
    target_sources(am_unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/application/common/am.manifest)
  endif()
  target_compile_definitions(am_unit_tests PRIVATE AM_JOBS_STORAGE_TESTS=1)
  target_sources(am_unit_tests PRIVATE unit/test_jobs_services.cpp)
  find_package(ZLIB REQUIRED)
  find_package(unofficial-sqlite3 CONFIG REQUIRED)
  target_sources(am_unit_tests PRIVATE unit/test_manifest_codec.cpp unit/test_manifest_wide.cpp
    unit/test_manifest_semantics.cpp
    unit/test_asset_service.cpp
    unit/test_library.cpp unit/test_job_store.cpp
    unit/test_sqlite.cpp unit/test_indexer.cpp unit/test_index_scale.cpp unit/test_database_checks.cpp unit/test_sync.cpp unit/test_trash.cpp unit/test_import_ready.cpp unit/test_independent_copy.cpp unit/test_open_recovery.cpp
    unit/zip_builder.cpp unit/test_zip_reader.cpp unit/test_zip_stream.cpp unit/test_zip_probe.cpp
    unit/test_zip_writer.cpp unit/test_zip_writer_large.cpp unit/test_zip_writer_interop.cpp
    unit/test_state_journal.cpp unit/test_commit_protocol.cpp unit/test_asset_repository.cpp)
  add_executable(am_commit_crash_helper integration/commit_crash_helper.cpp)
  target_link_libraries(am_commit_crash_helper PRIVATE am::storage)
  am_apply_defaults(am_commit_crash_helper)
  add_dependencies(am_unit_tests am_commit_crash_helper)
  add_executable(am_repository_crash_helper integration/asset_repository_crash_helper.cpp)
  target_link_libraries(am_repository_crash_helper PRIVATE am::storage)
  am_apply_defaults(am_repository_crash_helper)
  add_dependencies(am_unit_tests am_repository_crash_helper)
  add_executable(am_import_crash_helper unit/test_import_ready.cpp)
  target_compile_definitions(am_import_crash_helper PRIVATE AM_IMPORT_HELPER=1)
  target_link_libraries(am_import_crash_helper PRIVATE am::application)
  am_apply_defaults(am_import_crash_helper)
  add_dependencies(am_unit_tests am_import_crash_helper)
  target_compile_definitions(am_unit_tests PRIVATE AM_IMPORT_HELPER_PATH="$<TARGET_FILE:am_import_crash_helper>")
  add_executable(am_open_recovery_helper unit/test_open_recovery.cpp)
  target_compile_definitions(am_open_recovery_helper PRIVATE AM_OPEN_RECOVERY_HELPER=1)
  target_link_libraries(am_open_recovery_helper PRIVATE am::application)
  am_apply_defaults(am_open_recovery_helper)
  add_dependencies(am_unit_tests am_open_recovery_helper)
  target_compile_definitions(am_unit_tests PRIVATE AM_OPEN_HELPER_PATH="$<TARGET_FILE:am_open_recovery_helper>")
  target_link_libraries(am_unit_tests PRIVATE unofficial::sqlite3::sqlite3)
  target_link_libraries(am_unit_tests PRIVATE ZLIB::ZLIB)
  target_compile_definitions(am_unit_tests PRIVATE
    AM_INDEX_SCHEMA="${PROJECT_SOURCE_DIR}/schemas/sql/index.sql"
    AM_STATE_JOB_SCHEMA="${PROJECT_SOURCE_DIR}/schemas/sql/state.sql"
    AM_MANIFEST_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/manifest/s7"
    AM_MANIFEST_SCHEMA="${PROJECT_SOURCE_DIR}/schemas/manifest-1.0.schema.json"
    AM_ZIP_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/zip"
    AM_ZIP_CACHE="${PROJECT_SOURCE_DIR}/.cache/zip-tests"
    AM_COMMIT_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/commit-tests"
    AM_REPO_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/repo-tests"
    AM_ASSET_SERVICE_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/cli-tests/api"
    AM_LIBRARY_TEST_ROOT="${PROJECT_SOURCE_DIR}/.cache/library-tests"
    AM_GOLDEN_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/golden"
    AM_REPO_HELPER="$<TARGET_FILE:am_repository_crash_helper>"
    AM_COMMIT_HELPER="$<TARGET_FILE:am_commit_crash_helper>")
  if(WIN32)
    target_compile_definitions(am_unit_tests PRIVATE _WIN32_WINNT=0x0A00)
  endif()
  if(WIN32)
    target_link_libraries(am_unit_tests PRIVATE psapi)
  endif()
endif()
am_apply_defaults(am_unit_tests)
gtest_discover_tests(am_unit_tests DISCOVERY_MODE PRE_TEST
  TEST_FILTER "*-ExportStreaming.*:FaultSpace.*:FaultSqlitePipeline.*:*Real.*:ImportAuditPeriodic.*"
  XML_OUTPUT_DIR "${PROJECT_BINARY_DIR}/gtest-xml")
if(AM_WITH_CONTAINER)
  set(_audit_cases WideDirectory ZipMetadata FolderBoundaries)
  if(AM_WITH_ARCHIVE_HOST)
    list(APPEND _audit_cases CopySuffixReaders)
  endif()
  foreach(_case IN LISTS _audit_cases)
    add_test(NAME ImportAuditPeriodic.${_case} COMMAND am_unit_tests
      --gtest_filter=ImportAuditPeriodic.${_case}
      --gtest_output=xml:${PROJECT_BINARY_DIR}/gtest-xml/ImportAuditPeriodic.${_case}.xml)
    set_tests_properties(ImportAuditPeriodic.${_case} PROPERTIES LABELS "periodic;req:NFR-14.4.3")
  endforeach()
endif()
set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${PROJECT_SOURCE_DIR}/tests/support/scratch_fixtures.cmake")
set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${PROJECT_SOURCE_DIR}/tests/integration/analysis_fixtures.cmake")

if(AM_WITH_CONTAINER)
  add_test(NAME export_streaming_measurement
    COMMAND am_unit_tests --gtest_filter=ExportStreaming.IncompressibleSizesRecordPeakAndResidualMemory)
  set_tests_properties(export_streaming_measurement PROPERTIES LABELS "periodic;req:K-116;req:NFR-14.2.3" TIMEOUT 900)
endif()

# Python-based checks: architecture (ADR-0024) and the manifest schema 1.0 (ADR-0036 item 8, ADR-0039).
# - Default: a missing jsonschema module makes schema_check FAIL (not a silent SKIP).
# - Local opt-out: -DAM_ALLOW_PYTHON_SKIP=ON turns that into an explicit SKIP.
# - CI: -DAM_REQUIRE_PYTHON_TESTS=ON makes a missing interpreter or module a configure error.
option(AM_PYTHON_TESTS "Register Python-based checks (arch_check, schema_check)" ON)
option(AM_REQUIRE_PYTHON_TESTS "Fail configuration if Python checks cannot run (CI)" OFF)
option(AM_ALLOW_PYTHON_SKIP "Locally report schema_check as SKIP when jsonschema is missing" OFF)
set(AM_PYTHON_EXTRA_PATH "${PROJECT_SOURCE_DIR}/.cache/pylib" CACHE PATH
    "Extra Python path for test-only modules such as jsonschema")

if(AM_REQUIRE_PYTHON_TESTS AND (NOT AM_PYTHON_TESTS OR AM_ALLOW_PYTHON_SKIP))
  message(FATAL_ERROR "AM_REQUIRE_PYTHON_TESTS=ON contradicts AM_PYTHON_TESTS=OFF / AM_ALLOW_PYTHON_SKIP=ON")
endif()

if(AM_PYTHON_TESTS)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(NOT Python3_Interpreter_FOUND)
    if(AM_REQUIRE_PYTHON_TESTS)
      message(FATAL_ERROR "Python 3 is required for arch_check and schema_check")
    endif()
    message(WARNING "Python 3 not found: arch_check and schema_check are not registered")
  else()
    if(AM_WITH_CONTAINER)
      add_test(NAME OpenCopy.Process
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_open_copy_process.py
          $<TARGET_FILE:am_copy_process> ${PROJECT_SOURCE_DIR}/.cache/open-copy-tests/process)
      add_test(NAME OpenCopy.ReturnProcess
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_open_copy_process.py
          $<TARGET_FILE:am_copy_process> ${PROJECT_SOURCE_DIR}/.cache/open-copy-tests/process --return)
      set_tests_properties(OpenCopy.Process OpenCopy.ReturnProcess PROPERTIES LABELS "req:ADR-0064" TIMEOUT 300)
    endif()
    add_test(NAME small_volume_driver
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_small_volume_driver.py)
    set_tests_properties(small_volume_driver PROPERTIES LABELS "fault;req:K-117;req:K-122" TIMEOUT 60)
    add_test(NAME audit_build_contracts
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_audit_build.py)
    set_tests_properties(audit_build_contracts PROPERTIES LABELS "req:ADR-0024;req:K-123" TIMEOUT 60)
    add_test(NAME ci_check_skips
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_check_skips.py)
    set_tests_properties(ci_check_skips PROPERTIES LABELS "req:K-123" TIMEOUT 60)
    add_test(NAME scratch_producer
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_scratch_producer.py)
    set_tests_properties(scratch_producer PROPERTIES LABELS "unit" TIMEOUT 60)
    add_test(NAME scale_operations
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_scale_operations.py)
    set_tests_properties(scale_operations PROPERTIES LABELS "req:K-112" TIMEOUT 60)
    add_test(NAME writer_oracle
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/test_writer_oracle.py)
    set_tests_properties(writer_oracle PROPERTIES LABELS "req:K-121;req:NFR-14.4.3" TIMEOUT 60)
    if(WIN32)
      add_test(NAME small_volume_script
        COMMAND powershell.exe -NoProfile -NonInteractive -Command
          "& ([scriptblock]::Create([IO.File]::ReadAllText('tests/unit/test_small_volume_script.ps1')))")
      set_tests_properties(small_volume_script PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" LABELS "fault;req:K-117;req:K-122" TIMEOUT 60)
    endif()
    add_test(NAME req_report_selftest
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/coverage/req_report.py --selftest)
    set_tests_properties(req_report_selftest PROPERTIES LABELS "req:ADR-0029")
    add_test(NAME golden_regen_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/fixtures/make_golden_zips.py
        --root ${PROJECT_SOURCE_DIR} --check)
    set_tests_properties(golden_regen_check PROPERTIES LABELS "req:K-3;req:K-6;req:ADR-0035")
    add_test(NAME zip_quine_regen_check
      COMMAND ${Python3_EXECUTABLE} -I -X utf8 ${PROJECT_SOURCE_DIR}/tools/fixtures/make_zip_quine.py
        --check ${PROJECT_SOURCE_DIR}/tests/fixtures/zip_quine/r.zip)
    set_tests_properties(zip_quine_regen_check PROPERTIES LABELS "req:SC-1;req:K-6")
    if(AM_WITH_CONTAINER)
      if(TARGET am_diag_export_test_driver)
        foreach(_am_diag_case json text unchanged)
          add_test(NAME cli_diagnostic_placeholders_${_am_diag_case}
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_diagnostic_placeholders_cli.py
              --am $<TARGET_FILE:am_cli> --driver $<TARGET_FILE:am_diag_export_test_driver>
              --root ${PROJECT_SOURCE_DIR}/.cache/diagnostic-placeholders-cli-tests
              --metadata-root ${PROJECT_SOURCE_DIR}/.cache/diag-export-cases --case ${_am_diag_case})
          set_tests_properties(cli_diagnostic_placeholders_${_am_diag_case} PROPERTIES LABELS "req:NFR-14.4.9;req:K-130" TIMEOUT 120)
          set_property(TEST cli_diagnostic_placeholders_${_am_diag_case} APPEND PROPERTY FIXTURES_SETUP am_schema_scratch)
        endforeach()
      endif()
      add_test(NAME log_word_ranges_check COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/tools/gen_log_word_ranges.py --check)
      set_tests_properties(log_word_ranges_check PROPERTIES LABELS "req:NFR-14.4.9;req:K-130")
      add_test(NAME message_catalog_check
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/tools/message_catalog_check.py --root ${PROJECT_SOURCE_DIR})
      set_tests_properties(message_catalog_check PROPERTIES LABELS "req:ADR-0032;req:ADR-0034")
      if(TARGET am_cli)
      foreach(_analysis_case levels exit_codes redact reuse signal)
        add_test(NAME cli_analyze_${_analysis_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_analyze_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/analysis-cli-tests
            --reports ${PROJECT_SOURCE_DIR}/.cache/analysis-reports
            --source ${PROJECT_SOURCE_DIR} --pylib ${AM_PYTHON_EXTRA_PATH} --case ${_analysis_case})
        set_tests_properties(cli_analyze_${_analysis_case} PROPERTIES LABELS "req:ADR-0029;req:SC-4;req:SC-14" TIMEOUT 180)
        set_property(TEST cli_analyze_${_analysis_case} APPEND PROPERTY FIXTURES_SETUP am_schema_scratch)
      endforeach()
      if(AM_WITH_ARCHIVE_HOST)
        add_test(NAME cli_archive_engine COMMAND ${Python3_EXECUTABLE} -I
          ${PROJECT_SOURCE_DIR}/tests/cli/test_archive_version_cli.py --am $<TARGET_FILE:am_cli>
          --work ${PROJECT_SOURCE_DIR}/.cache/archive-version-cli/${CMAKE_SYSTEM_NAME})
        set_tests_properties(cli_archive_engine PROPERTIES LABELS "archive_host;req:ADR-0040;req:K-37" TIMEOUT 90)
      endif()
      file(GLOB _am_import_cases LIST_DIRECTORIES true CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tests/fixtures/import/*")
      foreach(_am_case_dir IN LISTS _am_import_cases)
        if(EXISTS "${_am_case_dir}/case.json")
          set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_am_case_dir}/case.json")
          get_filename_component(_am_case_name "${_am_case_dir}" NAME)
          file(READ "${_am_case_dir}/case.json" _am_case_json)
          string(JSON _am_req_count LENGTH "${_am_case_json}" req)
          set(_am_case_labels import_corpus)
          math(EXPR _am_req_last "${_am_req_count} - 1")
          foreach(_am_req_i RANGE 0 ${_am_req_last})
            string(JSON _am_req GET "${_am_case_json}" req ${_am_req_i})
            list(APPEND _am_case_labels "req:${_am_req}")
          endforeach()
          add_test(NAME import_corpus.${_am_case_name}
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/import_corpus/run_import_corpus.py
              --am $<TARGET_FILE:am_cli> --cases ${PROJECT_SOURCE_DIR}/tests/fixtures/import
              --work ${CMAKE_BINARY_DIR}/import_corpus --case ${_am_case_name})
          set_tests_properties(import_corpus.${_am_case_name} PROPERTIES LABELS "${_am_case_labels}" SKIP_RETURN_CODE 77 TIMEOUT 180)
        endif()
      endforeach()
      foreach(_am_fault_unit JournalFullBeforeAndAfterReplacement IndexFullAfterConfirmedCommitWarnsAndRemainsRecoverable IndexTransactionFull OperationLogFull ImportJournalFull ExportCheckpointFull RecoveryFull)
        add_test(NAME FaultSqlitePipeline.${_am_fault_unit}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/run_fault_unit.py
            --tests $<TARGET_FILE:am_unit_tests> --helper $<TARGET_FILE:am_fault_process_helper>
            --name FaultSqlitePipeline.${_am_fault_unit} --work ${PROJECT_SOURCE_DIR}/.cache/fault-unit)
        set_tests_properties(FaultSqlitePipeline.${_am_fault_unit} PROPERTIES LABELS "fault;req:K-117;req:K-122;req:ADR-0033" TIMEOUT 300)
      endforeach()
      add_test(NAME import_corpus_regen_check
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/fixtures/make_import_cases.py
          --cases ${PROJECT_SOURCE_DIR}/tests/fixtures/import --work ${CMAKE_BINARY_DIR}/import_corpus_regen --check)
      set_tests_properties(import_corpus_regen_check PROPERTIES LABELS "import_corpus;req:ADR-0029;req:SC-1")
      add_test(NAME import_corpus_selftest
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/import_corpus/test_runner_self.py)
      set_tests_properties(import_corpus_selftest PROPERTIES LABELS "import_corpus;req:ADR-0029;req:SC-13")
      add_test(NAME cli_export
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_export_cli.py
          --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/export-cli-tests --project ${PROJECT_SOURCE_DIR})
      set_tests_properties(cli_export PROPERTIES LABELS "req:K-10;req:K-46;req:K-127;req:NFR-14.5.6" TIMEOUT 180)
      add_test(NAME BackupProcess
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_backup_capability.py
          --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_backup_process_helper>
          --work ${PROJECT_SOURCE_DIR}/.cache/backup-process)
      set_tests_properties(BackupProcess PROPERTIES LABELS "req:K-118;req:K-119;req:K-120;req:ADR-0030" SKIP_RETURN_CODE 77 TIMEOUT 600)
      add_test(NAME BackupRestoreProcess
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_backup_process.py
          --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_backup_process_helper>
          --work ${PROJECT_SOURCE_DIR}/.cache/backup-process --selective-only)
      set_tests_properties(BackupRestoreProcess PROPERTIES LABELS "req:K-120;req:ADR-0030" TIMEOUT 600)
      if(WIN32)
        # T-055: library writes require verified NTFS (Linux stays read_only_default).
        add_test(NAME cli_restore_text
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_restore_text_cli.py
            --am $<TARGET_FILE:am_cli> --work ${PROJECT_SOURCE_DIR}/.cache/restore-text-cli)
        set_tests_properties(cli_restore_text PROPERTIES LABELS "req:K-120;req:ADR-0034" TIMEOUT 180)
      endif()
      add_test(NAME cli_state_recovery
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_state_recovery_cli.py
          --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/fault-cli)
      set_tests_properties(cli_state_recovery PROPERTIES LABELS "fault;req:K-117;req:K-122;req:ADR-0007" TIMEOUT 180)
      foreach(_am_writer_case owner window queue race)
        add_test(NAME WriterProcess.${_am_writer_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_writer_process.py
            --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
            --fault-helper $<TARGET_FILE:am_fault_process_helper>
            --work ${PROJECT_SOURCE_DIR}/.cache/writer-process --case ${_am_writer_case})
        set_tests_properties(WriterProcess.${_am_writer_case} PROPERTIES
          LABELS "writer;req:K-123;req:K-121;req:NFR-14.4.3;req:ADR-0031" TIMEOUT 900)
      endforeach()
      # Independent inputs with their own libraries: one test took 12 of its 15 minutes on an HDD.
      foreach(_am_writer_mode folder zip nested between)
        add_test(NAME WriterProcess.imports_${_am_writer_mode}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_writer_process.py
            --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
            --fault-helper $<TARGET_FILE:am_fault_process_helper>
            --work ${PROJECT_SOURCE_DIR}/.cache/writer-process --case imports --mode import_${_am_writer_mode})
        set_tests_properties(WriterProcess.imports_${_am_writer_mode} PROPERTIES
          LABELS "writer;req:K-123;req:K-121;req:NFR-14.4.3;req:ADR-0031" TIMEOUT 900)
      endforeach()
      foreach(_am_busy_case metadata copy)
        add_test(NAME SqliteBusyProcess.${_am_busy_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_sqlite_busy_process.py
            --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
            --work ${PROJECT_SOURCE_DIR}/.cache/sqlite-busy-process --case ${_am_busy_case})
        set_tests_properties(SqliteBusyProcess.${_am_busy_case} PROPERTIES
          LABELS "writer;req:K-123" SKIP_RETURN_CODE 77 TIMEOUT 180)
      endforeach()
      add_test(NAME WriterProcess.periodic
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_writer_process.py
          --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
          --work ${PROJECT_SOURCE_DIR}/.cache/writer-process --case race --iterations 100)
      set_tests_properties(WriterProcess.periodic PROPERTIES
        LABELS "periodic;writer;req:K-123;req:ADR-0031" TIMEOUT 1800)
      add_test(NAME small_volume
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/run_small_volume.py
          --tests $<TARGET_FILE:am_small_volume_tests> --helper $<TARGET_FILE:am_fault_process_helper>
          --work ${PROJECT_SOURCE_DIR}/.cache/small-volume-runs)
      set_tests_properties(small_volume PROPERTIES LABELS "periodic;small_volume;req:K-117;req:K-122" SKIP_RETURN_CODE 77 TIMEOUT 900)
      foreach(_am_fault_unit ReadyAndCopyPreflight ReadyAndCopyDuringWrite ExportDuringWrite SelectiveExportPreflight DiagnosticExportDuringWrite ImportInputs)
        add_test(NAME FaultSpace.${_am_fault_unit}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/run_fault_unit.py
            --tests $<TARGET_FILE:am_unit_tests> --helper $<TARGET_FILE:am_fault_process_helper>
            --name FaultSpace.${_am_fault_unit} --work ${PROJECT_SOURCE_DIR}/.cache/fault-unit)
        set_tests_properties(FaultSpace.${_am_fault_unit} PROPERTIES LABELS "fault;req:K-117;req:K-122;req:ADR-0033" TIMEOUT 300)
      endforeach()
      foreach(_am_fault_case init copy ready ready_replace lifecycle rebuild sync operation_log recovery state_lock state_readonly wal_loss import_folder import_zip import_nested import_between export_full export_files diagnostic)
        # Server acceptance runs the fault label separately with ctest -L fault -j 1.
        # Concurrent load can exhaust the seed helper's 30-second budget.
        add_test(NAME FaultProcess.${_am_fault_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/unit/run_fault_process.py
            --helper $<TARGET_FILE:am_fault_process_helper> --work ${PROJECT_SOURCE_DIR}/.cache/fault-process --mode ${_am_fault_case})
        # Hypothesis: generous stalled-process guard for three repetitions per checkpoint.
        set_tests_properties(FaultProcess.${_am_fault_case} PROPERTIES LABELS "fault;req:K-117;req:K-122" TIMEOUT 900)
        if(_am_fault_case STREQUAL "state_readonly")
          set_tests_properties(FaultProcess.${_am_fault_case} PROPERTIES SKIP_RETURN_CODE 77)
        endif()
      endforeach()
      foreach(_am_e2e_case import-transfer ready-transfer copy-transfer index-rebuild trash-roundtrip selective-export)
        add_test(NAME e2e-${_am_e2e_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/e2e/run_e2e.py
            --am $<TARGET_FILE:am_cli> --work ${CMAKE_BINARY_DIR}/e2e --case e2e-${_am_e2e_case})
        # Hypothesis: generous process guard, not a product performance target.
        set_tests_properties(e2e-${_am_e2e_case} PROPERTIES LABELS "e2e;req:K-10;req:K-22;req:K-31" TIMEOUT 900)
      endforeach()
      set_property(TEST e2e-index-rebuild APPEND PROPERTY LABELS "req:K-122")
      set_property(TEST e2e-copy-transfer APPEND PROPERTY LABELS "req:ADR-0036")
      add_test(NAME e2e_selftest COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/e2e/test_e2e_self.py)
      set_tests_properties(e2e_selftest PROPERTIES LABELS "e2e;req:K-22;req:ADR-0029")
      add_test(NAME e2e_portability_bundle
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/e2e/run_e2e.py
          --am $<TARGET_FILE:am_cli> --work ${CMAKE_BINARY_DIR}/e2e
          --bundle ${PROJECT_SOURCE_DIR}/build/e2e/portability)
      set_tests_properties(e2e_portability_bundle PROPERTIES LABELS "e2e;req:K-10;req:K-22;req:K-31" TIMEOUT 900)
      # A8-007: the read-only validation case must still run on Linux.
      foreach(_case IN ITEMS redirected_progress_is_text_on_stderr run_and_repeat enqueue_and_jobs_run
                             deferred_and_failed_results invalid_and_overlapping_plan)
        add_test(NAME cli_import_run_${_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_import_run_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/import-run-cli-tests --case ${_case})
        set_tests_properties(cli_import_run_${_case} PROPERTIES
          LABELS "req:SC-1;req:SC-2;req:K-5;req:K-121" TIMEOUT 180 SKIP_RETURN_CODE 77)
      endforeach()
      if(AM_WITH_ARCHIVE_HOST)
        add_test(NAME cli_import_archive
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_import_archive_cli.py
            --am $<TARGET_FILE:am_cli> --root ${CMAKE_BINARY_DIR}/import_archive_cli)
        set_tests_properties(cli_import_archive PROPERTIES LABELS "req:SC-4;req:SC-6;req:ADR-0040" TIMEOUT 180)
        add_test(NAME cli_import_copy_suffix
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_import_copy_suffix_cli.py
            --am $<TARGET_FILE:am_cli> --root ${CMAKE_BINARY_DIR}/import_copy_suffix_cli)
        set_tests_properties(cli_import_copy_suffix PROPERTIES LABELS "req:SC-6;req:SC-13;req:ADR-0029" TIMEOUT 180)
      endif()
      add_test(NAME cli_import_zip
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_import_zip_cli.py
          --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/import-zip-cli-tests)
      set_tests_properties(cli_import_zip PROPERTIES LABELS "req:SC-1;req:SC-10;req:K-5;req:K-6" TIMEOUT 180)
      foreach(_am_import_case summary errors profiles folders matching_parameters ready overlap signal)
        if(_am_import_case STREQUAL "summary")
          set(_am_import_name cli_import_scan)
        else()
          set(_am_import_name cli_import_scan_${_am_import_case})
        endif()
        add_test(NAME ${_am_import_name}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_import_scan_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/import-scan-cli-tests
            --source ${PROJECT_SOURCE_DIR} --pylib ${AM_PYTHON_EXTRA_PATH} --case ${_am_import_case})
        set_tests_properties(${_am_import_name} PROPERTIES LABELS "req:SC-1;req:SC-2;req:SC-3;req:SC-13;req:SC-14;req:SC-15" TIMEOUT 180)
      endforeach()
      foreach(_am_log_case default_logging configuration failures concurrent commit export killed live_quota orphan)
        if(_am_log_case STREQUAL "default_logging")
          set(_am_log_name cli_logging)
        elseif(_am_log_case STREQUAL "killed")
          set(_am_log_name FileLog.ErrorSurvivesKilledProcess)
        else()
          set(_am_log_name cli_logging_${_am_log_case})
        endif()
        add_test(NAME ${_am_log_name}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_logging_cli.py
            --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_log_crash_helper>
            --root ${PROJECT_SOURCE_DIR}/.cache/logging-cli-tests --source ${PROJECT_SOURCE_DIR}
            --pylib ${AM_PYTHON_EXTRA_PATH} --case ${_am_log_case})
        set_tests_properties(${_am_log_name} PROPERTIES LABELS "req:NFR-14.4.9;req:K-130" TIMEOUT 120)
      endforeach()
      set_tests_properties(cli_logging_commit PROPERTIES SKIP_REGULAR_EXPRESSION "Production writes require a verified fixed NTFS volume")
      foreach(_am_jobs_case verify decision failure_and_controls locked read_only_and_media signal)
        if(_am_jobs_case STREQUAL "read_only_and_media")
          set(_am_jobs_name cli_jobs)
        else()
          set(_am_jobs_name cli_jobs_${_am_jobs_case})
        endif()
        add_test(NAME ${_am_jobs_name}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_jobs_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/jobs-cli-tests --case ${_am_jobs_case})
        # Hypothesis: one case needs 89 s alone and up to 120 s next to a parallel build.
        set_tests_properties(${_am_jobs_name} PROPERTIES LABELS "req:K-115;req:K-121;req:NFR-14.4.3" TIMEOUT 240)
        if(NOT _am_jobs_case STREQUAL "read_only_and_media")
          set_tests_properties(${_am_jobs_name} PROPERTIES SKIP_REGULAR_EXPRESSION "Production writes require a verified fixed NTFS volume")
        endif()
      endforeach()
      foreach(_am_library_case init_info refusals missing_databases owner_lock rebuild_list sync trash add_ready copy verify verify_database_pages log log_writes)
        add_test(NAME cli_library_${_am_library_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_library_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/library-cli-tests --case ${_am_library_case})
        set_tests_properties(cli_library_${_am_library_case} PROPERTIES LABELS "req:K-7;req:K-123;req:ADR-0007;req:ADR-0031")
      endforeach()
      set_property(TEST cli_library_sync APPEND PROPERTY LABELS "req:K-3")
      set_property(TEST cli_library_trash APPEND PROPERTY LABELS "req:K-3")
      set_property(TEST cli_library_add_ready APPEND PROPERTY LABELS "req:K-31" "req:SC-14")
      set_property(TEST cli_library_copy APPEND PROPERTY LABELS "req:K-3")
      set_property(TEST cli_library_verify cli_library_verify_database_pages APPEND PROPERTY LABELS "req:K-22")
      set_property(TEST cli_library_log cli_library_log_writes APPEND PROPERTY LABELS "req:NFR-14.4.9;req:K-31")
      set_tests_properties(cli_library_log_writes PROPERTIES SKIP_REGULAR_EXPRESSION "Production writes require a verified fixed NTFS volume")
      set_tests_properties(cli_library_rebuild_list cli_library_sync cli_library_trash cli_library_add_ready cli_library_copy PROPERTIES SKIP_REGULAR_EXPRESSION "Production writes require a verified fixed NTFS volume")
      add_test(NAME golden_zip
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/golden/run_golden.py
          --am $<TARGET_FILE:am_cli> --corpus ${PROJECT_SOURCE_DIR}/tests/fixtures/golden)
      set_tests_properties(golden_zip PROPERTIES LABELS "req:K-3;req:K-6;req:ADR-0035")
      foreach(_am_cli_case create_roundtrip create_refusals validate_verify inspect_minor extract json_examples development output_contract audit_contract)
        add_test(NAME cli_${_am_cli_case}
          COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/cli/test_asset_cli.py
            --am $<TARGET_FILE:am_cli> --root ${PROJECT_SOURCE_DIR}/.cache/cli-tests --case ${_am_cli_case})
        set_tests_properties(cli_${_am_cli_case} PROPERTIES LABELS "req:K-15;req:K-85;req:K-3;req:K-6")
      endforeach()
      endif()
      add_test(NAME zip_writer_interop
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/fixtures/check_written_zips.py
          ${PROJECT_SOURCE_DIR}/.cache/zip-tests --generator $<TARGET_FILE:am_unit_tests>)
      set_tests_properties(zip_writer_interop PROPERTIES LABELS "req:ADR-0006;req:ADR-0035")
      set_property(TEST zip_writer_interop APPEND PROPERTY FIXTURES_REQUIRED am_zip_interop_scratch)
    endif()
    add_test(NAME messages_qt_catalog_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/i18n/messages_catalog.py --check)
    add_test(NAME ts_status_cases
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/tools/test_ts_status.py)
    add_test(NAME ts_status_builtin
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/i18n/ts_status.py
              ${PROJECT_SOURCE_DIR}/src/application/gui/i18n/am_gui_en.ts)
    set_tests_properties(messages_qt_catalog_check ts_status_cases ts_status_builtin
      PROPERTIES LABELS "gui;req:ADR-0048;req:K-134")

    add_test(NAME gui_help_links
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/docs/check_links.py)
    set_tests_properties(gui_help_links PROPERTIES LABELS "gui;req:K-135;req:ADR-0047")

    add_test(NAME arch_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/arch_check/arch_check.py
              --root ${PROJECT_SOURCE_DIR} --build-dir ${PROJECT_BINARY_DIR})

    add_test(NAME name_encoding_cases_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/fixtures/make_name_encoding_cases.py --check)
    set_tests_properties(name_encoding_cases_check PROPERTIES LABELS "req:ADR-0041;req:SC-4")
    add_test(NAME codepage_tables_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/unicode/gen_codepage_tables.py --check
        --input ${PROJECT_SOURCE_DIR}/third_party/unicode/mappings-2.01
        --output ${PROJECT_SOURCE_DIR}/src/foundation/codepage_tables.inc)
    set_tests_properties(codepage_tables_check PROPERTIES LABELS "req:ADR-0041")
    add_test(NAME unicode_tables_check
      COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/unicode/gen_unicode_tables.py --check
              --data-dir ${PROJECT_SOURCE_DIR}/third_party/unicode/17.0.0
              --output ${PROJECT_SOURCE_DIR}/src/foundation/unicode_tables.inc)
    set_tests_properties(unicode_tables_check PROPERTIES LABELS "req:ADR-0035")

    set(_am_schema_args --root ${PROJECT_SOURCE_DIR} --pylib ${AM_PYTHON_EXTRA_PATH})
    if(AM_REQUIRE_PYTHON_TESTS)
      execute_process(
        COMMAND ${Python3_EXECUTABLE} -I -c
                "import sys; sys.path.insert(0, sys.argv[1]); import jsonschema" ${AM_PYTHON_EXTRA_PATH}
        RESULT_VARIABLE _am_jsonschema_rc OUTPUT_QUIET ERROR_QUIET)
      if(NOT _am_jsonschema_rc EQUAL 0)
        message(FATAL_ERROR "Python module 'jsonschema' is required for schema_check (pip install jsonschema)")
      endif()
    elseif(AM_ALLOW_PYTHON_SKIP)
      list(APPEND _am_schema_args --allow-skip)
    endif()
    add_test(NAME schema_check
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/schema/schema_check.py ${_am_schema_args})
    set_tests_properties(schema_check PROPERTIES SKIP_RETURN_CODE 77 LABELS "schema;req:ADR-0036;req:ADR-0037")
    set_property(TEST schema_check APPEND PROPERTY FIXTURES_REQUIRED am_schema_scratch)

    # SQLite contracts (standard library only): exact uint64 TEXT in index.sql (ADR-0037 item 10).
    add_test(NAME sql_check
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/schema/sql_check.py --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(sql_check PROPERTIES LABELS "schema;req:ADR-0006;req:ADR-0007;req:ADR-0037")
  endif()
endif()

if(TARGET am_cli)
  add_subdirectory(performance/gen_library)
  if(Python3_Interpreter_FOUND)
    add_test(NAME cli_multi_library COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_multi_library.py --am $<TARGET_FILE:am_cli>
      --generator $<TARGET_FILE:am_gen_library> --work ${PROJECT_SOURCE_DIR}/.cache/t112/cli-${CMAKE_SYSTEM_NAME}
      --pylib=${AM_PYTHON_EXTRA_PATH})
    set_tests_properties(cli_multi_library PROPERTIES LABELS "req:K-15;req:K-62")
    add_test(NAME cli_catalog_query COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_catalog_query.py --am $<TARGET_FILE:am_cli>
      --generator $<TARGET_FILE:am_gen_library> --work ${PROJECT_SOURCE_DIR}/.cache/catalog-query-cli/${CMAKE_SYSTEM_NAME}
      --pylib=${AM_PYTHON_EXTRA_PATH})
    set_tests_properties(cli_catalog_query PROPERTIES LABELS "req:K-15;req:K-62")
    add_test(NAME cli_catalog_session COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_catalog_session.py --am $<TARGET_FILE:am_cli>
      --generator $<TARGET_FILE:am_gen_library> --helper $<TARGET_FILE:am_catalog_session_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/catalog-session/${CMAKE_SYSTEM_NAME} --pylib ${AM_PYTHON_EXTRA_PATH}
      --images $<BOOL:${AM_WITH_IMAGES}>)
    set_tests_properties(cli_catalog_session PROPERTIES LABELS "req:K-15;req:K-61;req:ADR-0044" TIMEOUT 300)
    foreach(_point committed checkpoint reject)
      add_test(NAME MetadataBulkProcess.${_point} COMMAND ${Python3_EXECUTABLE} -I
        ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_metadata_bulk_process.py --point ${_point}
        --helper $<TARGET_FILE:am_writer_process_helper> --am $<TARGET_FILE:am_cli>
        --work ${PROJECT_SOURCE_DIR}/.cache/metadata-bulk-process/${CMAKE_SYSTEM_NAME}/${_point})
      set_tests_properties(MetadataBulkProcess.${_point} PROPERTIES LABELS "req:K-64")
    endforeach()
    add_test(NAME cli_metadata_bulk COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_metadata_bulk.py
      --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/metadata-bulk-cli/${CMAKE_SYSTEM_NAME} --pylib ${AM_PYTHON_EXTRA_PATH})
    set_tests_properties(cli_metadata_bulk PROPERTIES LABELS "req:K-63;req:K-64;req:K-65")
    add_test(NAME cli_asset_files COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_asset_files.py
      --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/t121/cli/${CMAKE_SYSTEM_NAME} --pylib ${AM_PYTHON_EXTRA_PATH})
    set_tests_properties(cli_asset_files PROPERTIES LABELS "req:ADR-0058" TIMEOUT 900)
    add_test(NAME cli_model_axis COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_model_axis.py
      --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/model-axis-cli/${CMAKE_SYSTEM_NAME} --pylib ${AM_PYTHON_EXTRA_PATH})
    set_tests_properties(cli_model_axis PROPERTIES LABELS "req:K-15;req:K-66" TIMEOUT 900)
    add_test(NAME cli_asset_files_process COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_asset_files_process.py --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/t121/process/${CMAKE_SYSTEM_NAME})
    set_tests_properties(cli_asset_files_process PROPERTIES LABELS "req:ADR-0058;req:ADR-0025" TIMEOUT 900)
    add_test(NAME cli_metadata COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_metadata_cli.py
      --am $<TARGET_FILE:am_cli> --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/metadata-cli-tests/${CMAKE_SYSTEM_NAME} --pylib ${AM_PYTHON_EXTRA_PATH})
    add_test(NAME WindowOwnerProcess.lock_and_release COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_window_owner.py --helper $<TARGET_FILE:am_writer_process_helper>
      --am $<TARGET_FILE:am_cli> --work ${PROJECT_SOURCE_DIR}/.cache/t109/process/${CMAKE_SYSTEM_NAME})
    set_tests_properties(WindowOwnerProcess.lock_and_release PROPERTIES LABELS "req:ADR-0054;req:K-123" TIMEOUT 300)
    add_test(NAME MetadataProcess.stale_read COMMAND ${Python3_EXECUTABLE} -I
      ${CMAKE_CURRENT_SOURCE_DIR}/cli/test_metadata_process.py --helper $<TARGET_FILE:am_writer_process_helper>
      --work ${PROJECT_SOURCE_DIR}/.cache/metadata-process/${CMAKE_SYSTEM_NAME})
    set_tests_properties(cli_metadata MetadataProcess.stale_read PROPERTIES LABELS "req:K-15;req:K-66")
  endif()
endif()

if(AM_WITH_CONTAINER)
  set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${PROJECT_SOURCE_DIR}/tests/integration/match_fixtures.cmake")
  if(Python3_EXECUTABLE)
    add_test(NAME match_reference_check COMMAND ${Python3_EXECUTABLE} -I
      ${PROJECT_SOURCE_DIR}/tests/tools/minhash_reference.py --check-header ${PROJECT_SOURCE_DIR}/tests/unit/match_reference.hpp)
    set_tests_properties(match_reference_check PROPERTIES LABELS "req:ADR-0042;req:K-40")
  endif()
endif()

if(Python3_EXECUTABLE)
  add_test(NAME image_reference_check COMMAND ${Python3_EXECUTABLE} -I
    ${PROJECT_SOURCE_DIR}/tests/tools/image_hash_reference.py)
  set_tests_properties(image_reference_check PROPERTIES LABELS "req:K-40;req:K-41;req:ADR-0042")
endif()

if(AM_WITH_CONTAINER AND TARGET am_cli AND Python3_EXECUTABLE)
  if(AM_WITH_IMAGES)
    set(_image_test cli_images)
    set(_image_args)
  else()
    set(_image_test cli_images_noimages)
    set(_image_args --noimages)
  endif()
  add_test(NAME ${_image_test} COMMAND ${Python3_EXECUTABLE} -I
    ${PROJECT_SOURCE_DIR}/tests/cli/test_images_cli.py --am $<TARGET_FILE:am_cli>
    --fixture $<TARGET_FILE:am_image_fixture_helper> --images ${PROJECT_SOURCE_DIR}/tests/fixtures/images
    --work ${PROJECT_SOURCE_DIR}/.cache/lookup-cli-tests ${_image_args})
  set_tests_properties(${_image_test} PROPERTIES LABELS "req:K-40;req:K-41;req:K-70;req:K-84" TIMEOUT 360)
  if(AM_WITH_IMAGES)
    set_property(TEST ${_image_test} APPEND PROPERTY FIXTURES_SETUP am_schema_scratch)
  endif()
      add_test(NAME cli_lookup COMMAND ${Python3_EXECUTABLE} -I
        ${PROJECT_SOURCE_DIR}/tests/cli/test_lookup_cli.py --am $<TARGET_FILE:am_cli>
        --fixture $<TARGET_FILE:am_lookup_fixture_helper> --writer $<TARGET_FILE:am_writer_process_helper>
        --work ${PROJECT_SOURCE_DIR}/.cache/lookup-cli-tests
        --artifacts ${PROJECT_SOURCE_DIR}/.cache/lookup-result-cases)
      set_tests_properties(cli_lookup PROPERTIES LABELS "req:K-70;req:K-84;req:K-109;req:SC-15" TIMEOUT 300)
      set_property(TEST cli_lookup APPEND PROPERTY FIXTURES_SETUP am_schema_scratch)
    add_test(NAME cli_relations COMMAND ${Python3_EXECUTABLE} -I
      ${PROJECT_SOURCE_DIR}/tests/cli/test_relations_cli.py --am $<TARGET_FILE:am_cli>
      --work ${PROJECT_SOURCE_DIR}/.cache/relations-cli-tests)
    set_tests_properties(cli_relations PROPERTIES LABELS "req:K-45;req:K-46;req:K-47" TIMEOUT 300)
    set_property(TEST cli_relations APPEND PROPERTY FIXTURES_SETUP am_schema_scratch)
  foreach(_match_case json_pages_and_text_evidence atomic_out_and_usage_errors incompatible_index_is_not_rebuilt ctrl_c_removes_partial_file writer_held_allows_read_only_cli)
    add_test(NAME cli_match_${_match_case} COMMAND ${Python3_EXECUTABLE} -I
      ${PROJECT_SOURCE_DIR}/tests/cli/test_match_cli.py --am $<TARGET_FILE:am_cli>
      --root ${PROJECT_SOURCE_DIR}/.cache/match-cli-tests --helper $<TARGET_FILE:am_writer_process_helper> --case ${_match_case})
    set_tests_properties(cli_match_${_match_case} PROPERTIES LABELS "req:K-40;req:K-41;req:K-44" TIMEOUT 120)
  endforeach()
endif()

# Local additions that need prepared data.
include(real/tests.cmake OPTIONAL)
include(performance/periodic.cmake OPTIONAL)

# Keep the fault and small-volume cases isolated even under ctest -j.
get_property(_am_tests DIRECTORY PROPERTY TESTS)
foreach(_am_test IN LISTS _am_tests)
  get_property(_am_labels TEST "${_am_test}" PROPERTY LABELS)
  if("fault" IN_LIST _am_labels OR "small_volume" IN_LIST _am_labels)
    set_property(TEST "${_am_test}" PROPERTY RUN_SERIAL TRUE)
  endif()
endforeach()
