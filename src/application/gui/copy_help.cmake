set(source "${CMAKE_CURRENT_LIST_DIR}/../../../docs/user")
file(COPY "${source}/cli.md" "${source}/gui" DESTINATION "${dest}"
  FILES_MATCHING PATTERN "*.md" PATTERN "*.png" PATTERN "README.md" EXCLUDE)
