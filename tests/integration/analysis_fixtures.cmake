# New analysis producers share the existing schema consumer and ownership protocol.
foreach(_analysis_test IN LISTS am_unit_tests_TESTS)
  if(_analysis_test MATCHES "^Analyze\\.")
    set_tests_properties("${_analysis_test}" PROPERTIES FIXTURES_SETUP am_schema_scratch)
  endif()
endforeach()
