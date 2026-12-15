cmake_minimum_required(VERSION 3.24)
project(sdvx_training LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Windows x64 is required")
endif()
if(MINGW)
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Windows cross-builds require LLVM MinGW Clang for structured exception handling")
  endif()
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-fms-extensions>)
  add_compile_definitions(_WIN32_WINNT=0x0A00 WINVER=0x0A00)
  add_link_options(-static)
endif()
include(FetchContent)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.93.0 GIT_SHALLOW TRUE GIT_SUBMODULES "")
FetchContent_Declare(minhook GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git GIT_TAG v1.3.4 GIT_SHALLOW TRUE GIT_SUBMODULES "")
FetchContent_MakeAvailable(imgui minhook)
# Keep MinHook headers and development libraries out of the install tree.
set_property(DIRECTORY "${minhook_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
file(READ "${imgui_SOURCE_DIR}/LICENSE.txt" TRAINING_IMGUI_LICENSE)
file(READ "${minhook_SOURCE_DIR}/LICENSE.txt" TRAINING_MINHOOK_LICENSE)
string(ASCII 239 187 191 TRAINING_UTF8_BOM)
foreach(license TRAINING_IMGUI_LICENSE TRAINING_MINHOOK_LICENSE)
  string(REGEX REPLACE "^${TRAINING_UTF8_BOM}" "" ${license} "${${license}}")
endforeach()
configure_file(src/ui/about.hpp.in generated/training_about.hpp @ONLY)
# The distribution version is independent of the compiler configuration.
set(RELEASE_VERSION "" CACHE STRING "Release X.Y.Z (empty for timestamped CI builds)")
set(training_version_header "${CMAKE_CURRENT_BINARY_DIR}/generated/training_version.hpp")
set(training_version_resource "${CMAKE_CURRENT_BINARY_DIR}/generated/trainingmaster_version.rc")
add_custom_target(training_build_version
  COMMAND "${CMAKE_COMMAND}"
    "-DRELEASE_VERSION=${RELEASE_VERSION}"
    "-DTRAINING_VERSION_HEADER=${training_version_header}"
    "-DTRAINING_VERSION_RESOURCE=${training_version_resource}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_version.cmake"
  BYPRODUCTS "${training_version_header}" "${training_version_resource}"
  VERBATIM)
add_library(imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC d3d9 dwmapi)

# Runtime libraries shared with the replay tests and preview.
add_library(training_log STATIC src/platform/log.cpp)
target_link_libraries(training_log PRIVATE shell32)
add_library(training_reverse_audio STATIC src/core/reverse_audio.cpp src/core/pitch_shift.cpp)
target_link_libraries(training_reverse_audio PUBLIC mfplat mfreadwrite mfuuid ole32)
add_library(training_core STATIC src/core/session.cpp src/core/chart.cpp src/core/musical_timing.cpp)
target_link_libraries(training_core PUBLIC training_reverse_audio PRIVATE training_log)
add_library(training_song_info STATIC src/core/song_info.cpp)
target_link_libraries(training_song_info PUBLIC ole32 oleaut32 windowscodecs)

add_library(training_profile STATIC src/native/profile.cpp src/native/profile_checks.cpp)
add_library(training_game STATIC src/game/game_policy.cpp src/game/scene_transition.cpp
  src/game/practice_stage.cpp src/game/judgment_filter.cpp src/game/loop_score.cpp)
target_link_libraries(training_game PUBLIC training_profile PRIVATE training_log)
add_library(training_shortcuts STATIC src/game/shortcuts.cpp src/game/game_input.cpp)
target_link_libraries(training_shortcuts PUBLIC training_core)
foreach(feature autoplay camera song_visuals gauge lane_speed draw_clock)
  add_library(training_${feature} STATIC src/game/${feature}.cpp)
endforeach()

add_library(training_preferences STATIC src/ui/preferences.cpp)
add_library(training_ui STATIC src/ui/overlay.cpp src/ui/chart_view.cpp src/ui/judgement_monitor.cpp)
add_dependencies(training_ui training_build_version)
target_include_directories(training_ui PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(training_ui PUBLIC training_core training_song_info training_autoplay training_preferences imgui minhook)

add_library(sdvx_training SHARED src/app/dllmain.cpp src/game/game.cpp)
if(NOT RELEASE_VERSION STREQUAL "")
  target_sources(sdvx_training PRIVATE "${training_version_resource}")
endif()
target_link_libraries(sdvx_training PRIVATE training_game training_ui training_shortcuts training_camera
  training_lane_speed training_draw_clock training_gauge training_song_visuals)
set_target_properties(sdvx_training PROPERTIES OUTPUT_NAME trainingmaster PREFIX "")
add_custom_target(training_ini
  COMMAND "${CMAKE_COMMAND}" "-DTRAINING_INI_DIR=$<TARGET_FILE_DIR:sdvx_training>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/install_ini.cmake"
  VERBATIM)
add_dependencies(sdvx_training training_ini)
install(TARGETS sdvx_training RUNTIME DESTINATION . COMPONENT Runtime)
install(SCRIPT cmake/install_ini.cmake COMPONENT Runtime)

set(TRAINING_DEPLOY_DIR "" CACHE PATH "Game modules directory for automatic Release DLL deployment (empty disables deployment)")
if(TRAINING_DEPLOY_DIR)
  set(training_deploy_command
    "${CMAKE_COMMAND}"
    "-DTRAINING_DEPLOY_SOURCE=$<TARGET_FILE:sdvx_training>"
    "-DTRAINING_DEPLOY_DIR=${TRAINING_DEPLOY_DIR}"
    "-DTRAINING_DEPLOY_CONFIG=$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/deploy.cmake")
  add_custom_command(TARGET sdvx_training POST_BUILD COMMAND ${training_deploy_command} VERBATIM)
  add_custom_target(training_deploy ALL COMMAND ${training_deploy_command}
    DEPENDS sdvx_training COMMENT "Deploying Release DLL to the game modules directory" VERBATIM)
endif()

# Developer-only programs. The scanner is never a plugin dependency.
add_library(training_scanner STATIC EXCLUDE_FROM_ALL src/native/scan/profile_scan.cpp src/native/scan/autoplay_resolver.cpp)
target_include_directories(training_scanner PRIVATE ${minhook_SOURCE_DIR}/src)
target_link_libraries(training_scanner PRIVATE minhook)
add_executable(training_profile_gen EXCLUDE_FROM_ALL src/app/profile_gen.cpp)
target_link_libraries(training_profile_gen PRIVATE training_scanner training_profile)
add_executable(training_verify EXCLUDE_FROM_ALL src/app/verify.cpp)
target_link_libraries(training_verify PRIVATE minhook training_profile)
add_executable(training_preview WIN32 EXCLUDE_FROM_ALL src/app/preview.cpp)
target_link_libraries(training_preview PRIVATE training_ui)
set(TRAINING_PREVIEW_CONTENTS "" CACHE PATH "Local game contents directory for the standalone preview")
target_compile_definitions(training_preview PRIVATE TRAINING_PREVIEW_CONTENTS=L"${TRAINING_PREVIEW_CONTENTS}")
add_executable(training_loader EXCLUDE_FROM_ALL src/app/loader.cpp)

enable_testing()
include(cmake/tests.cmake)

# Keep project flags off third-party and custom targets.
get_property(training_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(t IN LISTS training_targets)
  get_target_property(kind ${t} TYPE)
  if(kind STREQUAL "UTILITY" OR NOT t MATCHES "^(training_|sdvx_training$)")
    continue()
  endif()
  target_include_directories(${t} PRIVATE src)
  target_compile_definitions(${t} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  if(MSVC)
    target_compile_options(${t} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8>")
  endif()
endforeach()
if(MINGW)
  foreach(t training_profile_gen training_preview training_loader training_verify training_camera_tests training_chart_tests
            training_gauge_tests training_loop_score_tests training_lane_speed_tests training_draw_clock_tests training_reverse_audio_tests training_song_info_tests
            training_scene_tests training_stage_tests training_track_end_tests training_song_visuals_tests)
    target_link_options(${t} PRIVATE -municode)
  endforeach()
endif()
