# Builds the metrics libraries as .klib bundles, then runs a copy of the demo
# app that depends on the bundles instead of the library directories.
#   cmake -DKIT=... -DPROJECTS=tests/data/projects -DWORK=<dir> -P bundle_project.cmake
# MODE=missing: the app lists only metrics-prometheus.klib, which needs metrics-core.
# MODE=tuples: the same for tuples-app and tuples-lib.
# MODE=widths: the same for widths-app and widths-lib.

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK}/libs ${WORK}/app)
set(app app)
set(name demo-app)
set(libs metrics-core metrics-prometheus)
if(MODE STREQUAL "tuples")
  set(app tuples-app)
  set(name tuples-app)
  set(libs tuples-lib)
elseif(MODE STREQUAL "widths")
  set(app widths-app)
  set(name widths-app)
  set(libs widths-lib)
endif()
foreach(lib ${libs})
  execute_process(COMMAND ${KIT} build ${PROJECTS}/${lib} -o ${WORK}/libs/${lib}.klib RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "building ${lib}.klib failed")
  endif()
endforeach()
file(COPY ${PROJECTS}/${app}/src DESTINATION ${WORK}/app)
if(MODE STREQUAL "missing")
  set(deps "metrics-prometheus = { path = \"../libs/metrics-prometheus.klib\" }\n")
elseif(MODE STREQUAL "tuples")
  set(deps "tuples-lib = { path = \"../libs/tuples-lib.klib\" }\n")
elseif(MODE STREQUAL "widths")
  set(deps "widths-lib = { path = \"../libs/widths-lib.klib\" }\n")
else()
  set(deps "metrics-core = { path = \"../libs/metrics-core.klib\" }\n"
           "metrics-prometheus = { path = \"../libs/metrics-prometheus.klib\" }\n")
endif()
file(WRITE ${WORK}/app/kit.toml "[module]\nname = \"${name}\"\nkind = \"app\"\n\n[dependencies]\n" ${deps})
# The library sources are not needed any more.
execute_process(COMMAND ${KIT} run ${WORK}/app RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}exit ${rc}")
