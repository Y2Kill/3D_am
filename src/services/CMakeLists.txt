# Application services (modules 8-13, 16-18): import/analyze, export, catalog and
# index, search, duplicates, preview, external editing sessions.
set(AM_SERVICES_SOURCES import/exclusion_rules.cpp export/categories.cpp export/names.cpp)
if(AM_WITH_CONTAINER)
  list(APPEND AM_SERVICES_SOURCES asset_files/service.cpp model_axis.cpp axis_jobs.cpp)
  list(APPEND AM_SERVICES_SOURCES metadata/service.cpp metadata/bulk.cpp metadata/suggestions.cpp metadata/result.cpp metadata/warning_key.cpp
    metadata/attention.cpp metadata/userdata.cpp metadata/userdata_collections.cpp metadata/userdata_dictionary.cpp)
  list(APPEND AM_SERVICES_SOURCES catalog/query.cpp catalog/query_service.cpp catalog/libraries.cpp)
  list(APPEND AM_SERVICES_SOURCES analyze/analyze.cpp analyze/handlers.cpp analyze/schema.cpp)
  list(APPEND AM_SERVICES_SOURCES match/features.cpp match/image_features.cpp match/visual.cpp match/match.cpp match/relations.cpp match/lookup.cpp catalog/indexer.cpp import/scan.cpp import/draft.cpp import/matching.cpp import/plan.cpp import/run.cpp import/zip_scan.cpp import/zip_execution.cpp import/project_3mf.cpp export/selection.cpp export/run.cpp)
  list(APPEND AM_SERVICES_SOURCES backup/manifest.cpp backup/files.cpp backup/create.cpp backup/verify.cpp backup/restore.cpp backup/restore_assets.cpp backup/restore_userdata.cpp)
  list(APPEND AM_SERVICES_SOURCES backup/schedule.cpp backup/jobs.cpp)
  find_package(jsoncons CONFIG REQUIRED)
  find_package(unofficial-sqlite3 CONFIG REQUIRED)
  set(AM_RELATIONS_SCHEMA "${PROJECT_SOURCE_DIR}/schemas/relations.v1.schema.json")
  file(READ "${AM_RELATIONS_SCHEMA}" AM_RELATIONS_SCHEMA_TEXT)
  string(REPLACE "\n" "\n)AMREL\"\nR\"AMREL(" AM_RELATIONS_SCHEMA_PARTS "${AM_RELATIONS_SCHEMA_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_RELATIONS_SCHEMA}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/relations_schema.hpp"
    CONTENT "#pragma once\ninline constexpr char relations_schema[] = R\"AMREL(${AM_RELATIONS_SCHEMA_PARTS})AMREL\";\n")
  set(AM_ANALYSIS_SCHEMA "${PROJECT_SOURCE_DIR}/schemas/analysis.v1.schema.json")
  file(READ "${AM_ANALYSIS_SCHEMA}" AM_ANALYSIS_SCHEMA_TEXT)
  string(REPLACE "\n" "\n)AMANALYSIS\"\nR\"AMANALYSIS(" AM_ANALYSIS_SCHEMA_PARTS "${AM_ANALYSIS_SCHEMA_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_ANALYSIS_SCHEMA}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/analysis_schema.hpp"
    CONTENT "#pragma once\ninline constexpr char analysis_schema[] = R\"AMANALYSIS(${AM_ANALYSIS_SCHEMA_PARTS})AMANALYSIS\";\n")
  file(READ "${PROJECT_SOURCE_DIR}/schemas/match-result.v1.schema.json" AM_MATCH_SCHEMA_TEXT)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/schemas/match-result.v1.schema.json")
  string(REPLACE "\n" "\n)AMMATCH\"\nR\"AMMATCH(" AM_MATCH_SCHEMA_PARTS "${AM_MATCH_SCHEMA_TEXT}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/match_schema.hpp"
    CONTENT "#pragma once\ninline constexpr char match_schema[] = R\"AMMATCH(${AM_MATCH_SCHEMA_PARTS})AMMATCH\";\n")
  find_package(pugixml CONFIG REQUIRED)
  set(AM_BACKUP_SCHEMA "${PROJECT_SOURCE_DIR}/schemas/backup.v1.schema.json")
  file(READ "${AM_BACKUP_SCHEMA}" AM_BACKUP_SCHEMA_TEXT)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_BACKUP_SCHEMA}")
  string(REPLACE "\n" "\n)AMBACK\"\nR\"AMBACK(" AM_BACKUP_SCHEMA_PARTS "${AM_BACKUP_SCHEMA_TEXT}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/backup_schema.hpp"
    CONTENT "#pragma once\ninline constexpr char backup_schema[] = R\"AMBACK(${AM_BACKUP_SCHEMA_PARTS})AMBACK\";\n")
  set(AM_IMPORT_SCHEMA "${PROJECT_SOURCE_DIR}/schemas/import-plan.v1.schema.json")
  file(READ "${AM_IMPORT_SCHEMA}" AM_IMPORT_SCHEMA_TEXT)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_TEXT})AMPLAN\";\n")
  set(AM_IMPORT_SCHEMA_V2 "${PROJECT_SOURCE_DIR}/schemas/import-plan.v2.schema.json")
  file(READ "${AM_IMPORT_SCHEMA_V2}" AM_IMPORT_SCHEMA_V2_TEXT)
  string(REPLACE "\n" "\n)AMPLAN\"\nR\"AMPLAN(" AM_IMPORT_SCHEMA_V2_PARTS "${AM_IMPORT_SCHEMA_V2_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA_V2}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema_v2.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema_v2[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_V2_PARTS})AMPLAN\";\n")
  set(AM_IMPORT_SCHEMA_V3 "${PROJECT_SOURCE_DIR}/schemas/import-plan.v3.schema.json")
  file(READ "${AM_IMPORT_SCHEMA_V3}" AM_IMPORT_SCHEMA_V3_TEXT)
  string(REPLACE "\n" "\n)AMPLAN\"\nR\"AMPLAN(" AM_IMPORT_SCHEMA_V3_PARTS "${AM_IMPORT_SCHEMA_V3_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA_V3}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema_v3.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema_v3[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_V3_PARTS})AMPLAN\";\n")
  set(AM_IMPORT_SCHEMA_V4 "${PROJECT_SOURCE_DIR}/schemas/import-plan.v4.schema.json")
  file(READ "${AM_IMPORT_SCHEMA_V4}" AM_IMPORT_SCHEMA_V4_TEXT)
  string(REPLACE "\n" "\n)AMPLAN\"\nR\"AMPLAN(" AM_IMPORT_SCHEMA_V4_PARTS "${AM_IMPORT_SCHEMA_V4_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA_V4}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema_v4.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema_v4[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_V4_PARTS})AMPLAN\";\n")
  set(AM_IMPORT_SCHEMA_V5 "${PROJECT_SOURCE_DIR}/schemas/import-plan.v5.schema.json")
  file(READ "${AM_IMPORT_SCHEMA_V5}" AM_IMPORT_SCHEMA_V5_TEXT)
  string(REPLACE "\n" "\n)AMPLAN\"\nR\"AMPLAN(" AM_IMPORT_SCHEMA_V5_PARTS "${AM_IMPORT_SCHEMA_V5_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA_V5}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema_v5.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema_v5[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_V5_PARTS})AMPLAN\";\n")
  set(AM_IMPORT_SCHEMA_V6 "${PROJECT_SOURCE_DIR}/schemas/import-plan.v6.schema.json")
  file(READ "${AM_IMPORT_SCHEMA_V6}" AM_IMPORT_SCHEMA_V6_TEXT)
  string(REPLACE "\n" "\n)AMPLAN\"\nR\"AMPLAN(" AM_IMPORT_SCHEMA_V6_PARTS "${AM_IMPORT_SCHEMA_V6_TEXT}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AM_IMPORT_SCHEMA_V6}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/import_schema_v6.hpp"
    CONTENT "#pragma once\ninline constexpr char import_schema_v6[] = R\"AMPLAN(${AM_IMPORT_SCHEMA_V6_PARTS})AMPLAN\";\n")
endif()
am_add_module(services
  SOURCES ${AM_SERVICES_SOURCES}
  DEPENDS am::foundation am::contracts am::domain am::jobs am::storage am::processing
  FORBID automation application gui)
if(AM_WITH_CONTAINER)
  target_link_libraries(am_services PRIVATE jsoncons::jsoncons pugixml::pugixml unofficial::sqlite3::sqlite3)
  target_include_directories(am_services PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
endif()
