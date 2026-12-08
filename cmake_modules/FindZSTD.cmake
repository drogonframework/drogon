# Find the Zstandard compression library (libzstd).
#
# This module defines:
#   ZSTD_FOUND         - whether the library and its header were found
#   ZSTD_INCLUDE_DIRS  - the directory of zstd.h
#   ZSTD_LIBRARIES     - the library to link
#   ZSTD_lib           - an imported target with both
include(FindPackageHandleStandardArgs)

# On Apple Silicon Macs, Homebrew installs to /opt/homebrew instead of
# /usr/local (Intel Macs). Detect the prefix dynamically so cmake finds
# dependencies regardless of Mac architecture.
if(APPLE)
    execute_process(
        COMMAND brew --prefix zstd
        OUTPUT_VARIABLE HOMEBREW_ZSTD_PREFIX
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
    if(HOMEBREW_ZSTD_PREFIX)
        list(APPEND CMAKE_PREFIX_PATH ${HOMEBREW_ZSTD_PREFIX})
    endif()
endif()

find_path(ZSTD_INCLUDE_DIR "zstd.h")

find_library(ZSTD_LIBRARY NAMES zstd zstd_static libzstd libzstd_static)

find_package_handle_standard_args(ZSTD
                                  REQUIRED_VARS
                                  ZSTD_LIBRARY
                                  ZSTD_INCLUDE_DIR
                                  FAIL_MESSAGE
                                  "Could NOT find ZSTD")

set(ZSTD_INCLUDE_DIRS ${ZSTD_INCLUDE_DIR})
set(ZSTD_LIBRARIES ${ZSTD_LIBRARY})

if(ZSTD_FOUND AND NOT TARGET ZSTD_lib)
  add_library(ZSTD_lib INTERFACE IMPORTED)
  set_target_properties(ZSTD_lib
                        PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
                                   "${ZSTD_INCLUDE_DIRS}"
                                   INTERFACE_LINK_LIBRARIES
                                   "${ZSTD_LIBRARIES}")
endif()

mark_as_advanced(ZSTD_INCLUDE_DIR ZSTD_LIBRARY)
