set(source "${CMAKE_CURRENT_LIST_DIR}/../../../docs/user")
file(GLOB guides LIST_DIRECTORIES true "${source}/*/gui")
foreach(guide IN LISTS guides)
  get_filename_component(parent "${guide}" DIRECTORY)
  get_filename_component(language "${parent}" NAME)
  file(COPY "${guide}" DESTINATION "${dest}/${language}"
    FILES_MATCHING PATTERN "*.md" PATTERN "*.png" PATTERN "README.md" EXCLUDE)
endforeach()
file(COPY "${source}/cli.md" "${source}/gui" DESTINATION "${dest}"
  FILES_MATCHING PATTERN "*.md" PATTERN "*.png" PATTERN "README.md" EXCLUDE)
