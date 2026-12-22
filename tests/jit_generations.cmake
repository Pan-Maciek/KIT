# The Kit JIT compiles itself: generation N+1 is built with N, N+2 with N+1, and the two are identical. N is the
# C++ JIT's (the bare kitrt), and N+1 is what the build carries. Nothing may fall back to the C++ JIT on the way.
#
#   cmake -DKITRT=<kitrt> -DKITRT_JIT=<kitrt-jit> -DKIT_IMAGE=<kit.kimg> -DJIT_IMAGE=<kitrt-jit.kimg>
#         -DWORK_DIR=<dir> -P jit_generations.cmake

file(REMOVE_RECURSE ${WORK_DIR})
file(MAKE_DIRECTORY ${WORK_DIR})
set(ENV{KIT_JIT_KIT} "")
set(ENV{KIT_GC_STRESS} "")

# generation(RUNTIME OUT): the JIT segment as the runtime RUNTIME makes it.
function(generation runtime out)
  execute_process(
    COMMAND ${runtime} --image ${KIT_IMAGE} -- compile --jit-runtime --runtime ${KITRT} --kimg ${JIT_IMAGE} -o ${out}
    RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "cannot build ${out} with ${runtime}:\n${o}\n${e}")
  endif()
endfunction()

function(same a b label)
  execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${a} ${b} RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${label}: ${a} and ${b} differ")
  endif()
endfunction()

generation(${KITRT} ${WORK_DIR}/gen1)
# From here on only the Kit JIT: any tier 0 or higher code of the C++ JIT ends the run.
set(ENV{KIT_NO_ASMJIT} 1)
set(ENV{KIT_TIER_CALLS} 1000000000)
set(ENV{KIT_TIER_LOOPS} 1000000000)
generation(${WORK_DIR}/gen1 ${WORK_DIR}/gen2)
generation(${WORK_DIR}/gen2 ${WORK_DIR}/gen3)
same(${WORK_DIR}/gen2 ${WORK_DIR}/gen3 "two generations of the Kit JIT")
same(${WORK_DIR}/gen2 ${KITRT_JIT} "the JIT the build carries")
