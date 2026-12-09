# End-to-end test of self-contained executables:
#   1. `kit build <SRC> -o <WORK>/<NAME>`
#   2. run it with ARGS and compare stdout with EXPECTED (a file) exactly
#   3. copy it into a fresh directory, delete the original and the source copy
#      it was built from, and run the copy from there (it must not depend on
#      the source file or the build tree)
#   4. run the copy again with KIT_GC_STRESS=1 if STRESS is set
#   5. if ARG_ERROR is set: run it without arguments, which must fail with a
#      message on stderr
#
#   cmake -DKIT=<kit> -DSRC=<file> -DWORK=<dir> -DNAME=<name> "-DARGS=a;b"
#         -DEXPECTED=<file> [-DSTRESS=1] [-DARG_ERROR=1] -P build_exe.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/build ${WORK}/src ${WORK}/moved ${WORK}/cwd)
set(exe ${WORK}/build/${NAME})
file(COPY ${SRC} DESTINATION ${WORK}/src)
get_filename_component(src_name ${SRC} NAME)

execute_process(COMMAND ${KIT} build ${WORK}/src/${src_name} -o ${exe} RESULT_VARIABLE rc ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kit build failed (${rc}):\n${err}")
endif()
file(READ ${EXPECTED} expected)

function(check_run label)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY ${WORK}/cwd
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label}: exited with ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT out STREQUAL expected)
    message(FATAL_ERROR "${label}: output mismatch\n--- expected\n${expected}\n--- got\n${out}")
  endif()
endfunction()

check_run("built executable" ${exe} ${ARGS})

file(COPY ${exe} DESTINATION ${WORK}/moved)
file(REMOVE_RECURSE ${WORK}/build ${WORK}/src)
check_run("moved executable" ${WORK}/moved/${NAME} ${ARGS})

if(STRESS)
  check_run("moved executable, KIT_GC_STRESS=1"
            ${CMAKE_COMMAND} -E env KIT_GC_STRESS=1 ${WORK}/moved/${NAME} ${ARGS})
endif()

if(ARG_ERROR)
  execute_process(COMMAND ${WORK}/moved/${NAME} WORKING_DIRECTORY ${WORK}/cwd
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(rc EQUAL 0 OR NOT err MATCHES "expects [0-9]+ argument")
    message(FATAL_ERROR "missing arguments: expected a failure, got exit ${rc}\nstderr:\n${err}")
  endif()
endif()
