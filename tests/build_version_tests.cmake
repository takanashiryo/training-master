if(NOT DEFINED TRAINING_VERSION_SCRIPT OR NOT DEFINED TRAINING_TEST_HEADER OR NOT DEFINED TRAINING_TEST_RESOURCE)
  message(FATAL_ERROR "Version test paths are required")
endif()

function(generate_version epoch expected_date)
  set(version "${ARGV2}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "TZ=UTC" "SOURCE_DATE_EPOCH=${epoch}"
    "${CMAKE_COMMAND}" "-DTRAINING_VERSION_HEADER=${TRAINING_TEST_HEADER}"
    "-DTRAINING_VERSION_RESOURCE=${TRAINING_TEST_RESOURCE}"
    "-DRELEASE_VERSION=${version}"
    -P "${TRAINING_VERSION_SCRIPT}"
    RESULT_VARIABLE result ERROR_VARIABLE error)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "Version generation failed: ${error}")
  endif()
  file(READ "${TRAINING_TEST_HEADER}" header)
  string(FIND "${header}" "version[]=\"${version}\"" version_position)
  if(version_position EQUAL -1 OR NOT header MATCHES "build_date\\[\\]=\"${expected_date}\"")
    message(FATAL_ERROR "Unexpected version or build date in generated header: ${header}")
  endif()
  file(READ "${TRAINING_TEST_RESOURCE}" resource)
  if(version STREQUAL "")
    if(NOT resource STREQUAL "")
      message(FATAL_ERROR "CI must clear the entire DLL version resource")
    endif()
    return()
  endif()
  if(resource MATCHES "Comments|Built ")
    message(FATAL_ERROR "Release metadata must omit the build date")
  endif()
  string(REPLACE "." "," numeric "${version}.0")
  foreach(field IN ITEMS
      "FILEVERSION ${numeric}\n"
      "PRODUCTVERSION ${numeric}\n"
      "VALUE \"CompanyName\", \"Takanashi Ryo\\0\""
      "VALUE \"FileVersion\", \"${version}\\0\""
      "VALUE \"LegalCopyright\", L\"Copyright \\x00A9 2026 Takanashi Ryo\\0\""
      "VALUE \"ProductVersion\", \"${version}\\0\"")
    string(FIND "${resource}" "${field}" position)
    if(position EQUAL -1)
      message(FATAL_ERROR "Missing ${field} in generated DLL version resource")
    endif()
  endforeach()
endfunction()

generate_version(1793534400 "2026-11-01 12:00")
file(TIMESTAMP "${TRAINING_TEST_HEADER}" before "%s" UTC)
file(TIMESTAMP "${TRAINING_TEST_RESOURCE}" resource_before "%s" UTC)
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1.1)
generate_version(1793534400 "2026-11-01 12:00")
file(TIMESTAMP "${TRAINING_TEST_HEADER}" after "%s" UTC)
file(TIMESTAMP "${TRAINING_TEST_RESOURCE}" resource_after "%s" UTC)
if(NOT before STREQUAL after)
  message(FATAL_ERROR "An unchanged build minute rewrote the version header")
endif()
if(NOT resource_before STREQUAL resource_after)
  message(FATAL_ERROR "An unchanged build minute rewrote the DLL version resource")
endif()
generate_version(1793534460 "2026-11-01 12:01")
generate_version(1793620800 "2026-11-02 12:00")
generate_version(1793620800 "" "1.2.3")
generate_version(1786233600 "" "0.10.65535")
foreach(invalid IN ITEMS "1.2" "1.2.3.4" "v1.2.3" "1.2.3-rc1" "01.2.3" "65536.0.0" "1.65536.0" "1.2.65536")
  execute_process(COMMAND "${CMAKE_COMMAND}" "-DTRAINING_VERSION_HEADER=${TRAINING_TEST_HEADER}"
    "-DRELEASE_VERSION=${invalid}" -P "${TRAINING_VERSION_SCRIPT}"
    RESULT_VARIABLE result ERROR_VARIABLE error)
  if(result EQUAL 0 OR NOT error MATCHES "RELEASE_VERSION")
    message(FATAL_ERROR "Expected invalid release version to be rejected: ${invalid}")
  endif()
endforeach()
# Switching back to CI must clear the release metadata and restore the date.
generate_version(1786233600 "2026-08-09 00:00")
