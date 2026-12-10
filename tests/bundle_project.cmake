# Builds the metrics libraries as .klib bundles, then runs a copy of the demo
# app that depends on the bundles instead of the library directories.
#   cmake -DKIT=... -DPROJECTS=tests/data/projects -DWORK=<dir> -P bundle_project.cmake
# MODE=missing: the app lists only metrics-prometheus.klib, which needs metrics-core.

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/libs ${WORK}/app)
foreach(lib metrics-core metrics-prometheus)
  execute_process(COMMAND ${KIT} build ${PROJECTS}/${lib} -o ${WORK}/libs/${lib}.klib RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "building ${lib}.klib failed")
  endif()
endforeach()
file(COPY ${PROJECTS}/app/src DESTINATION ${WORK}/app)
if(MODE STREQUAL "missing")
  set(deps "metrics-prometheus = { path = \"../libs/metrics-prometheus.klib\" }\n")
else()
  set(deps "metrics-core = { path = \"../libs/metrics-core.klib\" }\n"
           "metrics-prometheus = { path = \"../libs/metrics-prometheus.klib\" }\n")
endif()
file(WRITE ${WORK}/app/kit.toml "[module]\nname = \"demo-app\"\nkind = \"app\"\n\n[dependencies]\n" ${deps})
# The library sources are not needed any more.
execute_process(COMMAND ${KIT} run ${WORK}/app RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}exit ${rc}")
