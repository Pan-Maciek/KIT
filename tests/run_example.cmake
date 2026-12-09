# Runs `kit run <ARGS>` and compares stdout with the file EXPECTED exactly.
#   cmake -DKIT=<kit> -DARGS="a;b;c" -DEXPECTED=<file> -P run_example.cmake
execute_process(COMMAND ${KIT} run ${ARGS}
                OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
file(READ ${EXPECTED} expected)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kit exited with ${rc}\nstderr:\n${err}\nstdout:\n${out}")
endif()
if(NOT out STREQUAL expected)
  message(FATAL_ERROR "output mismatch\n--- expected (${EXPECTED})\n${expected}\n--- got\n${out}")
endif()
