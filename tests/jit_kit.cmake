# The JIT written in Kit (jit/) against the C++ JIT: the same program must print the same, with the
# Kit JIT supplying the code of the bodies it can compile.
# cmake -DKIT=<kit> -DSOURCE_DIR=<repo> -DWORK_DIR=<dir> -P jit_kit.cmake

file(MAKE_DIRECTORY ${WORK_DIR})
set(image ${WORK_DIR}/leaves.kimg)
set(program ${SOURCE_DIR}/tests/data/jit/leaves.kit)

function(run out err)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY ${SOURCE_DIR} RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${ARGN}: exit ${rc}\n${o}\n${e}")
  endif()
  set(${out} "${o}" PARENT_SCOPE)
  set(${err} "${e}" PARENT_SCOPE)
endfunction()

run(ignored ignored ${KIT} build --image-only ${program} -o ${image})
run(expected ignored ${KIT} run ${program})
# Verification fails a collection that finds an old object holding a young one with no card marked.
set(ENV{KIT_GC_VERIFY} 1)
run(actual log ${KIT} run ${SOURCE_DIR}/jit/precompile ${image})
if(NOT actual STREQUAL expected)
  message(FATAL_ERROR "output differs from the C++ JIT's:\n${actual}")
endif()
# The program's four functions, at least: a Kit JIT that compiles nothing would pass the comparison.
if(NOT log MATCHES "kit-jit: compiled ([0-9]+) of" OR CMAKE_MATCH_1 LESS 4)
  message(FATAL_ERROR "too few bodies were compiled by the Kit JIT:\n${log}")
endif()

# The same through the switch that makes the Kit JIT the tier 0 compiler of an ordinary run.
set(host ${WORK_DIR}/jit-host.kimg)
set(ENV{KIT_JIT_KIT} "")
run(ignored ignored ${KIT} build --image-only ${SOURCE_DIR}/jit/host -o ${host})
set(ENV{KIT_JIT_KIT} ${host})
run(actual log ${KIT} run --log jit ${program})
if(NOT actual STREQUAL expected)
  message(FATAL_ERROR "output differs with KIT_JIT_KIT:\n${actual}")
endif()
if(NOT log MATCHES "with the Kit JIT")
  message(FATAL_ERROR "KIT_JIT_KIT compiled nothing:\n${log}")
endif()
