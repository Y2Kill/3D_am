# Keep the existing Linux dependency policy; only the archive engine is shared.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
if(PORT STREQUAL "7zip")
  set(VCPKG_LIBRARY_LINKAGE dynamic)
  set(VCPKG_FIXUP_ELF_RPATH ON)
endif()
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
