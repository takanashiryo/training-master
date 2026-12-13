# Both a local build and a staged install can contain user-edited preferences.
if(NOT DEFINED TRAINING_INI_DIR)
  set(TRAINING_INI_DIR "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
endif()
if(NOT EXISTS "${TRAINING_INI_DIR}/trainingmaster.ini")
  file(MAKE_DIRECTORY "${TRAINING_INI_DIR}")
  file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/../trainingmaster.ini" "${TRAINING_INI_DIR}/trainingmaster.ini")
endif()
