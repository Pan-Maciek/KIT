# The JIT written in Kit (jit/) against the C++ JIT (KIT_JIT_KIT=0): the same program must print the same and
# end the same way, with the Kit JIT supplying the code. It does so three ways: as the precompiler of an image,
# as another JIT named by KIT_JIT_KIT, and as the one the runtime carries, alone (KIT_NO_ASMJIT).
# cmake -DKIT=<kit> -DSOURCE_DIR=<repo> -DWORK_DIR=<dir> -DNAMES=<programs of tests/data/jit> [-DIMAGES=<projects>]
#       -P jit_kit.cmake

file(MAKE_DIRECTORY ${WORK_DIR})
set(host ${WORK_DIR}/jit-host.kimg)

# What a command did: its exit code and both streams, without the Kit JIT's own report lines.
function(run out log)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY ${SOURCE_DIR} RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
  set(${log} "${e}" PARENT_SCOPE)
  string(REGEX REPLACE "kit-jit: [^\n]*\n" "" e "${e}")
  string(REGEX REPLACE "jit: info: [^\n]*\n|\\[[^\n]*\\]\\[jit\\][^\n]*\n" "" e "${e}")
  set(${out} "exit ${rc}\n${o}\nstderr:\n${e}" PARENT_SCOPE)
endfunction()

function(build image)
  execute_process(COMMAND ${KIT} build --image-only ${ARGN} -o ${image} WORKING_DIRECTORY ${SOURCE_DIR}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "cannot build ${ARGN}:\n${o}\n${e}")
  endif()
endfunction()

set(ENV{KIT_JIT_KIT} "")
build(${host} ${SOURCE_DIR}/jit/host)

set(compared ${NAMES})
list(REMOVE_ITEM compared stale)
foreach(name ${compared})
  set(program tests/data/jit/${name}.kit)
  set(image ${WORK_DIR}/${name}.kimg)
  build(${image} ${program})
  set(ENV{KIT_JIT_KIT} 0)
  set(ENV{KIT_GC_VERIFY} "")
  # These programs' loops would leave for the C++ JIT before the templates they test had run.
  if(name STREQUAL alloc OR name STREQUAL wide)
    set(ENV{KIT_TIER_CALLS} 1000000000)
    set(ENV{KIT_TIER_LOOPS} 1000000000)
  else()
    set(ENV{KIT_TIER_CALLS} "")
    set(ENV{KIT_TIER_LOOPS} "")
  endif()
  run(expected ignored ${KIT} run ${program})

  # With no other code generator at hand and nothing tiering up: the carried Kit JIT, in `kit run` and in a
  # built executable.
  set(tier_calls "$ENV{KIT_TIER_CALLS}")
  set(tier_loops "$ENV{KIT_TIER_LOOPS}")
  set(ENV{KIT_JIT_KIT} "")
  set(ENV{KIT_TIER_CALLS} 1000000000)
  set(ENV{KIT_TIER_LOOPS} 1000000000)
  set(ENV{KIT_NO_ASMJIT} 1)
  set(ENV{KIT_CHECK_FACTS} 1)  # what direct trait calls assumed holds of every type made
  run(actual log ${KIT} run --log jit ${program})
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${name}: with only the carried Kit JIT it differs:\n${actual}")
  endif()
  if(NOT log MATCHES "with the Kit JIT")
    message(FATAL_ERROR "${name}: the carried Kit JIT compiled nothing:\n${log}")
  endif()
  set(exe ${WORK_DIR}/${name}-exe)
  execute_process(COMMAND ${KIT} build ${program} -o ${exe} WORKING_DIRECTORY ${SOURCE_DIR} RESULT_VARIABLE rc
                  OUTPUT_VARIABLE o ERROR_VARIABLE e)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name}: cannot build an executable:\n${o}\n${e}")
  endif()
  run(actual log ${exe})
  string(REPLACE "${name}-exe: " "kit: " actual "${actual}")  # the program's own name in its messages
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${name}: built with the carried Kit JIT it differs:\n${actual}")
  endif()
  # A program that is precompiled whole starts no JIT, so that one that cannot be read does not matter.
  if(name STREQUAL leaves)
    set(ENV{KIT_JIT_KIT} /nonexistent)
    set(ENV{KIT_LOG} startup)
    run(actual log ${exe})
    set(ENV{KIT_LOG} "")
    if(NOT log MATCHES "install the code" OR log MATCHES "start the Kit JIT")
      message(FATAL_ERROR "${name}: a precompiled program started the Kit JIT:\n${actual}\n${log}")
    endif()
  endif()
  # The same with registers allocated across blocks. Its loops do not count, so they stay in Kit code.
  set(ENV{KIT_JIT_KIT} "")
  set(ENV{KIT_AOT_OPT} 1)
  execute_process(COMMAND ${KIT} build ${program} -o ${exe} WORKING_DIRECTORY ${SOURCE_DIR} RESULT_VARIABLE rc
                  OUTPUT_VARIABLE o ERROR_VARIABLE e)
  set(ENV{KIT_AOT_OPT} "")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name}: cannot build an executable with KIT_AOT_OPT:\n${o}\n${e}")
  endif()
  set(ENV{KIT_GC_VERIFY} 1)  # references live in registers: a collection has to find them in their slots
  # `dead` fits this heap only if the slots of its dead trees are cleared.
  if(name STREQUAL dead)
    set(ENV{KIT_MAX_HEAP} 25165824)
  endif()
  run(actual log ${exe})
  set(ENV{KIT_MAX_HEAP} "")
  set(ENV{KIT_GC_VERIFY} "")
  string(REPLACE "${name}-exe: " "kit: " actual "${actual}")
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${name}: built with KIT_AOT_OPT it differs:\n${actual}")
  endif()
  set(ENV{KIT_NO_ASMJIT} "")
  set(ENV{KIT_CHECK_FACTS} "")
  set(ENV{KIT_JIT_KIT} 0)
  set(ENV{KIT_TIER_CALLS} "${tier_calls}")
  set(ENV{KIT_TIER_LOOPS} "${tier_loops}")

  # Verification fails a collection that finds an old object holding a young one with no card marked.
  set(ENV{KIT_GC_VERIFY} 1)
  run(actual log ${KIT} run jit/precompile ${image})
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${name}: precompiled by the Kit JIT, it differs from the C++ JIT:\n${actual}")
  endif()
  # A body it cannot compile is left to the C++ JIT, which would pass the comparison.
  if(NOT log MATCHES "kit-jit: compiled ([0-9]+) of ([0-9]+)" OR NOT CMAKE_MATCH_1 EQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "${name}: the Kit JIT did not compile every body:\n${log}")
  endif()

  set(ENV{KIT_JIT_KIT} ${host})
  run(actual log ${KIT} run --log jit ${program})
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "${name}: with KIT_JIT_KIT it differs from the C++ JIT:\n${actual}")
  endif()
  if(NOT log MATCHES "with the Kit JIT" OR log MATCHES "compile [^\n]* tier 0 ")
    message(FATAL_ERROR "${name}: the C++ JIT compiled tier 0 code:\n${log}")
  endif()
  # Kit code counts its calls, so that a hot body moves on to the C++ JIT's higher tiers.
  if(name STREQUAL calls AND NOT log MATCHES "compiled fib with the Kit JIT.*compile fib tier 1")
    message(FATAL_ERROR "fib did not tier up from Kit code:\n${log}")
  endif()
  # Every way to find a callee: by color, by type arguments, in the closure, and none at all for an accessor.
  if(name STREQUAL virtual)
    foreach(body total retag choose same hashed apply read refill)
      if(NOT log MATCHES "compiled ${body} with the Kit JIT")
        message(FATAL_ERROR "virtual: ${body} was not compiled by the Kit JIT:\n${log}")
      endif()
    endforeach()
  endif()
  # Instantiations share code, whose direct calls, frameless leaves and loops read the pool.
  if(name STREQUAL generics)
    foreach(body "pick<Dog>" "at<Dog>" "describe<i32>")
      if(NOT log MATCHES "compiled ${body} with the Kit JIT \\([0-9]+ bytes, shared\\)")
        message(FATAL_ERROR "generics: ${body} does not share Kit code:\n${log}")
      endif()
    endforeach()
    set(ENV{KIT_TIER_LOOPS} 100)
    run(actual log ${KIT} run --log jit ${program})
    set(ENV{KIT_TIER_LOOPS} "")
    if(NOT actual STREQUAL expected OR NOT log MATCHES "compiled pick<Dog> with the Kit JIT.*osr pick<Dog> block")
      message(FATAL_ERROR "generics: leaving shared Kit code from a loop:\n${actual}\n${log}")
    endif()
  endif()
  # A hot loop leaves Kit code while it runs.
  if(name STREQUAL loops AND NOT log MATCHES "compiled sum with the Kit JIT.*osr sum block")
    message(FATAL_ERROR "sum did not leave Kit code from its loop:\n${log}")
  endif()
  # Once per tier at most: code that stays in the old loop asks again at every iteration.
  if(name STREQUAL loops)
    string(REGEX MATCHALL "osr sum block" entries "${log}")
    list(LENGTH entries count)
    if(count GREATER 3)
      message(FATAL_ERROR "sum asked for new code ${count} times")
    endif()
  endif()
endforeach()

set(ENV{KIT_TIER_CALLS} "")
set(ENV{KIT_TIER_LOOPS} "")

# Every body of a large program, which only has to start.
foreach(project ${IMAGES})
  get_filename_component(name ${project} NAME)
  set(image ${WORK_DIR}/${name}-whole.kimg)
  build(${image} ${project})
  set(ENV{KIT_JIT_KIT} 0)
  run(actual log ${KIT} run jit/precompile ${image})
  if(NOT log MATCHES "kit-jit: compiled ([0-9]+) of ([0-9]+)" OR NOT CMAKE_MATCH_1 EQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "${project}: the Kit JIT did not compile every body:\n${log}")
  endif()
endforeach()

# C functions and the runtime's own natives, with the Kit JIT's code calling their stubs.
if(IMAGES)
  set(ENV{KIT_JIT_KIT} ${host})
  run(actual log ${KIT} run --log jit tests/jit/c_interop.kit)
  if(NOT actual MATCHES "^exit 0\npassed\n" OR NOT log MATCHES "compiled main with the Kit JIT")
    message(FATAL_ERROR "c_interop: with the Kit JIT:\n${actual}")
  endif()
endif()

if(NOT "stale" IN_LIST NAMES)
  return()
endif()

# A frame reuses slots that an earlier one left references in. GC stress moves every object at each
# allocation, so that a slot the prologue did not zero is caught. Precompiled code is not loaded under
# stress; the switch compiles as the program runs.
# It runs from an image, so that the compiler is not stressed too.
set(program ${WORK_DIR}/stale.kimg)
set(ENV{KIT_JIT_KIT} 0)
build(${program} tests/data/jit/stale.kit)
run(expected ignored ${KIT} run ${program})
set(ENV{KIT_JIT_KIT} ${host})
run(actual log ${KIT} run --gc-stress --log jit ${program})
if(NOT actual STREQUAL expected)
  message(FATAL_ERROR "stale: under GC stress it differs:\n${actual}")
endif()
if(NOT log MATCHES "compiled reuse with the Kit JIT" OR NOT log MATCHES "compiled reuseWide with the Kit JIT")
  message(FATAL_ERROR "stale: reuse was not compiled by the Kit JIT:\n${log}")
endif()
