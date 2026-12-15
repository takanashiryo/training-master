if(NOT DEFINED TRAINING_VERSION_HEADER OR TRAINING_VERSION_HEADER STREQUAL "")
  message(FATAL_ERROR "TRAINING_VERSION_HEADER is required")
endif()

if(NOT DEFINED RELEASE_VERSION OR RELEASE_VERSION STREQUAL "")
  set(TRAINING_DLL_VERSION "")
  # Local build date; CMake honours SOURCE_DATE_EPOCH for reproducible builds.
  string(TIMESTAMP TRAINING_BUILD_DATE "%Y-%m-%d %H:%M")
  if(TRAINING_BUILD_DATE STREQUAL "")
    message(FATAL_ERROR "Could not determine the build date")
  endif()
else()
  # Each Windows VERSIONINFO component is an unsigned 16-bit integer.
  set(component "(0|[1-9][0-9]*)")
  if(NOT RELEASE_VERSION MATCHES "^${component}\\.${component}\\.${component}$")
    message(FATAL_ERROR "RELEASE_VERSION must be X.Y.Z without leading zeros")
  endif()
  if(CMAKE_MATCH_1 GREATER 65535 OR CMAKE_MATCH_2 GREATER 65535 OR CMAKE_MATCH_3 GREATER 65535)
    message(FATAL_ERROR "RELEASE_VERSION components must be at most 65535")
  endif()
  set(TRAINING_DLL_VERSION "${RELEASE_VERSION}")
  set(TRAINING_BUILD_DATE "")
endif()
get_filename_component(training_version_dir "${TRAINING_VERSION_HEADER}" DIRECTORY)
file(MAKE_DIRECTORY "${training_version_dir}")
file(CONFIGURE OUTPUT "${TRAINING_VERSION_HEADER}" CONTENT
"#pragma once
namespace training::about {
inline constexpr char version[]=\"@TRAINING_DLL_VERSION@\";
inline constexpr char build_date[]=\"@TRAINING_BUILD_DATE@\";
}
"
  @ONLY NEWLINE_STYLE UNIX)

if(NOT DEFINED TRAINING_VERSION_RESOURCE)
  return()
endif()
if(TRAINING_DLL_VERSION STREQUAL "")
  # Clear any previous release metadata when reusing the build directory.
  file(CONFIGURE OUTPUT "${TRAINING_VERSION_RESOURCE}" CONTENT "")
else()
  # Windows stores four numeric components in VERSIONINFO.
  string(REPLACE "." "," TRAINING_DLL_VERSION_NUMERIC "${TRAINING_DLL_VERSION}.0")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/trainingmaster_version.rc.in"
    "${TRAINING_VERSION_RESOURCE}" @ONLY NEWLINE_STYLE UNIX)
endif()
