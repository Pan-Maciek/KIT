# Link the same project from sources and from prebuilt parts. A stale relay
# only mentions the enums in its signatures, one nested inside Array.
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${PROJECTS}/numeric-enums-app" "${PROJECTS}/numeric-enums-lib"
     "${PROJECTS}/numeric-enums-relay" DESTINATION "${WORK}")
set(app "${WORK}/numeric-enums-app")
set(lib "${WORK}/numeric-enums-lib")
set(relay "${WORK}/numeric-enums-relay")
set(expected "Mul\ntrue\nPermission(0x5)\ntrue\n")

function(expect_output path)
  execute_process(COMMAND "${KIT}" run "${path}" OUTPUT_VARIABLE out COMMAND_ERROR_IS_FATAL ANY)
  if(NOT out STREQUAL expected)
    message(FATAL_ERROR "Unexpected output for ${path}: ${out}")
  endif()
endfunction()

expect_output("${app}")
execute_process(COMMAND "${KIT}" build "${lib}" -o "${lib}.klib" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${KIT}" build "${relay}" -o "${relay}.klib" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${app}/kit.toml" config)
string(REPLACE [=[../numeric-enums-lib"]=] [=[../numeric-enums-lib.klib"]=] config "${config}")
string(REPLACE [=[../numeric-enums-relay"]=] [=[../numeric-enums-relay.klib"]=] config "${config}")
file(WRITE "${app}/kit.toml" "${config}")
execute_process(COMMAND "${KIT}" build --image-only "${app}" -o "${WORK}/enums.kimg" COMMAND_ERROR_IS_FATAL ANY)
expect_output("${WORK}/enums.kimg")

# Keep the old .klib for the relay and substitute a library built with a
# different width but the same storage size and the same valid entry names.
file(READ "${lib}/src/Numbers.kit" original)
function(expect_incompatible name old_width new_width)
  string(REPLACE "${name} : UInt${old_width}" "${name} : UInt${new_width}" changed "${original}")
  file(WRITE "${lib}/src/Numbers.kit" "${changed}")
  execute_process(COMMAND "${KIT}" build "${lib}" -o "${lib}.klib" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${KIT}" run "${app}" RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(rc EQUAL 0 OR NOT err MATCHES "incompatible backing width for numeric enum .*numbers\\.${name}.*expected u${old_width}, found u${new_width}")
    message(FATAL_ERROR "Expected a backing-width error for ${name}, got exit ${rc}: ${err}")
  endif()
endfunction()

expect_incompatible(Operation 2 3)
expect_incompatible(Permission 3 4)

# A previously exhaustive consumer may not handle a new tag even if the width is unchanged.
string(REPLACE "Add, Sub, Mul" "Add, Sub, Mul, Div" changed "${original}")
file(WRITE "${lib}/src/Numbers.kit" "${changed}")
execute_process(COMMAND "${KIT}" build "${lib}" -o "${lib}.klib" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${KIT}" run "${app}" RESULT_VARIABLE rc ERROR_VARIABLE err)
if(rc EQUAL 0 OR NOT err MATCHES "incompatible.*Operation")
  message(FATAL_ERROR "Expected a stale enum membership error, got exit ${rc}: ${err}")
endif()
