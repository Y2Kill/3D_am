# Evaluated after GoogleTest discovery, before CTest schedules any test.
foreach(_scratch_test IN LISTS am_unit_tests_TESTS)
  if(_scratch_test MATCHES "^(LogRecord|ImportPlan|ImportScan|ImportZipScan|ImportZipPlan|DiagExport)\\.")
    set_tests_properties("${_scratch_test}" PROPERTIES FIXTURES_SETUP am_schema_scratch)
  endif()
  if(_scratch_test MATCHES "^ZipWriterInterop\\.")
    set_tests_properties("${_scratch_test}" PROPERTIES FIXTURES_SETUP am_zip_interop_scratch)
  endif()
endforeach()
