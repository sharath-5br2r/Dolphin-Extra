set(_ldflags "-s")
if(LIBRCLONE_BUILDMODE STREQUAL "c-shared")
  get_filename_component(_soname "${LIBRCLONE_OUTPUT}" NAME)
  set(_ldflags "-s -extldflags=-Wl,-soname,${_soname}")
endif()

set(_max_attempts 3)
set(_success FALSE)
foreach(_attempt RANGE 1 ${_max_attempts})
  execute_process(
    COMMAND "${GO_EXECUTABLE}" build -trimpath "-buildmode=${LIBRCLONE_BUILDMODE}" "-ldflags=${_ldflags}" -o "${LIBRCLONE_OUTPUT}" ./librclone
    WORKING_DIRECTORY "${RCLONE_SOURCE_DIR}"
    RESULT_VARIABLE _res
  )
  if(_res EQUAL 0)
    set(_success TRUE)
    break()
  endif()
  if(_attempt LESS _max_attempts)
    message(WARNING "librclone go build failed (attempt ${_attempt}/${_max_attempts}, exit ${_res}), retrying...")
  endif()
endforeach()

if(NOT _success)
  message(FATAL_ERROR "librclone go build failed after ${_max_attempts} attempts (last exit ${_res})")
endif()
