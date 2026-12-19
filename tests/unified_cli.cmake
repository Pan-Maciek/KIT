# End-to-end integration test for the unified self-hosted `kit` CLI.
#
#   cmake -DKITRT=<kitrt> -DKITC_IMAGE=<kitc.kimg> -DSTD_KIMG=<std.kimg>
#         -DSRC_DIR=<repo> -DWORK=<dir> -P unified_cli.cmake

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

include("${SRC_DIR}/cmake/stdlib.cmake")
list(APPEND RES_ARGS --resource "std.kimg=${STD_KIMG}")

function(run_expect label expected_rc expected_out)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL ${expected_rc})
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT "${expected_out}" STREQUAL "" AND NOT out STREQUAL "${expected_out}")
    message(FATAL_ERROR "${label}: stdout mismatch\n--- expected ---\n${expected_out}\n--- got ---\n${out}\n--- stderr ---\n${err}")
  endif()
endfunction()

function(run_match label expected_rc regex)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL ${expected_rc})
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT out MATCHES "${regex}")
    message(FATAL_ERROR "${label}: stdout did not match '${regex}'\n--- got ---\n${out}\n--- stderr ---\n${err}")
  endif()
endfunction()

set(KIT_SELF ${WORK}/kit-self)
run_expect("package kit-self" 0 ""
  ${KITRT} --image ${KITC_IMAGE} --
  --package --runtime ${KITRT} --kimg ${KITC_IMAGE} ${RES_ARGS} --precompile -o ${KIT_SELF})

# 1. run
run_expect("run fib 20" 0 "6765\n"
  ${KIT_SELF} run ${SRC_DIR}/examples/fib.kit 20)
run_expect("run fibLong 90" 0 "2880067194370816120\n"
  ${KIT_SELF} run ${SRC_DIR}/examples/fib.kit --entry fibLong 90)
run_expect("run project app" 0 "# hits 2\n# misses 1\n0\n"
  ${KIT_SELF} run ${SRC_DIR}/tests/data/projects/app)

# 2. check & compile --emit-kir
run_match("check gcd.kit" 0 ": ok\n$"
  ${KIT_SELF} check ${SRC_DIR}/tests/data/programs/gcd.kit)
run_match("check metrics-core" 0 ": ok\n$"
  ${KIT_SELF} check ${SRC_DIR}/tests/data/projects/metrics-core)
run_match("compile --emit-kir gcd.kit" 0 "fun gcd"
  ${KIT_SELF} compile --emit-kir ${SRC_DIR}/tests/data/programs/gcd.kit)

# 3. test
run_match("test Passing.kit" 0 "passed, 0 failed\n$"
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Passing.kit)
run_match("test Failing.kit" 1 "FAIL "
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Failing.kit)
run_match("test Failing.kit --filter still" 0 "1 passed, 0 failed\n$"
  ${KIT_SELF} test ${SRC_DIR}/tests/data/testrunner/Failing.kit --filter still)

execute_process(COMMAND ${KIT_SELF} test driver
                WORKING_DIRECTORY ${SRC_DIR}
                OUTPUT_VARIABLE drv_out ERROR_VARIABLE drv_err RESULT_VARIABLE drv_rc)
if(NOT drv_rc EQUAL 0 OR NOT drv_out MATCHES "passed, 0 failed\n$")
  message(FATAL_ERROR "test driver failed (rc=${drv_rc}):\n${drv_out}\n${drv_err}")
endif()

# 3b. version, machine-readable check and test output
run_expect("version" 0 "kit 0.1.0 (x86_64)\n"
  ${KIT_SELF} version)
run_expect("--version" 0 "kit 0.1.0 (x86_64)\n"
  ${KIT_SELF} --version)
run_expect("version --json" 0 "{\"version\":\"0.1.0\",\"arch\":\"x86_64\"}\n"
  ${KIT_SELF} version --json)

run_match("check --json gcd.kit" 0 "^\\{\"ok\":true,\"diagnostics\":\\[\\]\\}\n$"
  ${KIT_SELF} check --json ${SRC_DIR}/tests/data/programs/gcd.kit)
run_match("check --json type_error.kit" 1 "\"ok\":false.*\"line\":[0-9]+.*\"severity\":\"error\""
  ${KIT_SELF} check --json ${SRC_DIR}/tests/data/type_error.kit)

run_match("test --list Passing.kit" 0 "valueAssertions\t[^\n]*Passing\\.kit:[0-9]+\n"
  ${KIT_SELF} test --list ${SRC_DIR}/tests/data/testrunner/Passing.kit)
run_match("test --list --json Passing.kit" 0 "^\\{\"tests\":\\[\\{\"name\":\"[a-zA-Z]+\",\"file\":\"[^\"]*Passing\\.kit\",\"line\":[0-9]+,\"col\":[0-9]+\\}"
  ${KIT_SELF} test --list --json ${SRC_DIR}/tests/data/testrunner/Passing.kit)
run_match("test --list metrics-core" 0 "^metrics\\.countsIncrements\t[^\n]*RegistryTest\\.kit:[0-9]+\n$"
  ${KIT_SELF} test --list ${SRC_DIR}/tests/data/projects/metrics-core)
run_match("test --list --json metrics-core" 0 "^\\{\"tests\":\\[\\{\"name\":\"metrics\\.countsIncrements\""
  ${KIT_SELF} test --list --json ${SRC_DIR}/tests/data/projects/metrics-core)

run_match("test --json Passing.kit" 0 "^\\{\"passed\":4,\"failed\":0,"
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Passing.kit)
run_match("test --json Failing.kit" 1 "\"passed\":1,\"failed\":4.*\"status\":\"fail\""
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Failing.kit)
run_match("test --json Failing.kit --filter still" 0 "^\\{\"passed\":1,\"failed\":0,"
  ${KIT_SELF} test --json ${SRC_DIR}/tests/data/testrunner/Failing.kit --filter still)

# 3c. fmt (--stdout, --check, --diff, --stdin, in-place; a file with syntax errors is never rewritten)
set(FMT ${WORK}/fmt_work)
file(MAKE_DIRECTORY ${FMT})
file(WRITE ${FMT}/dirty.kit [==[
fun   main( )  {print("hi")}
]==])
file(WRITE ${FMT}/inplace.kit [==[
fun   main( )  {print("hi")}
]==])
file(WRITE ${FMT}/broken.kit [==[
fun main( {
    print("hi"
]==])
file(MD5 ${FMT}/dirty.kit dirty_md5)
file(MD5 ${FMT}/broken.kit broken_md5)
file(READ ${FMT}/dirty.kit dirty_text)

# --stdout prints the formatted text and leaves the file alone
execute_process(COMMAND ${KIT_SELF} fmt --stdout ${FMT}/dirty.kit
                OUTPUT_VARIABLE fmt_stdout ERROR_VARIABLE fmt_err RESULT_VARIABLE fmt_rc)
if(NOT fmt_rc EQUAL 0 OR NOT fmt_stdout MATCHES "fun main")
  message(FATAL_ERROR "fmt --stdout: rc=${fmt_rc}\n${fmt_stdout}\n${fmt_err}")
endif()
if(fmt_stdout STREQUAL dirty_text)
  message(FATAL_ERROR "fmt --stdout: the dirty file was already formatted")
endif()
file(MD5 ${FMT}/dirty.kit md5_now)
if(NOT md5_now STREQUAL dirty_md5)
  message(FATAL_ERROR "fmt --stdout changed dirty.kit on disk")
endif()

# --check reports a dirty file with exit 1, --diff prints a diff with exit 0
run_match("fmt --check dirty.kit" 1 "dirty\\.kit\n$"
  ${KIT_SELF} fmt --check ${FMT}/dirty.kit)
run_match("fmt --diff dirty.kit" 0 "--- a/.*dirty\\.kit\n\\+\\+\\+ b/.*dirty\\.kit\n@@ "
  ${KIT_SELF} fmt --diff ${FMT}/dirty.kit)
run_match("fmt --check --diff dirty.kit" 1 "--- a/.*dirty\\.kit\n\\+\\+\\+ b/.*dirty\\.kit\n@@ "
  ${KIT_SELF} fmt --check --diff ${FMT}/dirty.kit)
file(MD5 ${FMT}/dirty.kit md5_now)
if(NOT md5_now STREQUAL dirty_md5)
  message(FATAL_ERROR "fmt --diff changed dirty.kit on disk")
endif()

# in place: rewrites the file, after which --check passes
run_expect("fmt in place inplace.kit" 0 ""
  ${KIT_SELF} fmt ${FMT}/inplace.kit)
run_expect("fmt --check after in place" 0 ""
  ${KIT_SELF} fmt --check ${FMT}/inplace.kit)
file(READ ${FMT}/inplace.kit inplace_text)
if(NOT inplace_text STREQUAL fmt_stdout)
  message(FATAL_ERROR "fmt in place wrote different text than --stdout")
endif()

# --stdin reads standard input (the same text as --stdout)
execute_process(COMMAND ${KIT_SELF} fmt --stdin
                INPUT_FILE ${FMT}/dirty.kit
                OUTPUT_VARIABLE stdin_out ERROR_VARIABLE stdin_err RESULT_VARIABLE stdin_rc)
if(NOT stdin_rc EQUAL 0 OR NOT stdin_out STREQUAL fmt_stdout)
  message(FATAL_ERROR "fmt --stdin: rc=${stdin_rc}\n${stdin_out}\n${stdin_err}")
endif()
execute_process(COMMAND ${KIT_SELF} fmt --stdin --check
                INPUT_FILE ${FMT}/dirty.kit
                OUTPUT_VARIABLE stdin_out ERROR_VARIABLE stdin_err RESULT_VARIABLE stdin_rc)
if(NOT stdin_rc EQUAL 1)
  message(FATAL_ERROR "fmt --stdin --check: expected exit 1, got ${stdin_rc}\n${stdin_out}\n${stdin_err}")
endif()

# a file with syntax errors: exit 1 and no byte of it changes
run_expect("fmt --check broken.kit" 1 ""
  ${KIT_SELF} fmt --check ${FMT}/broken.kit)
run_expect("fmt in place broken.kit" 1 ""
  ${KIT_SELF} fmt ${FMT}/broken.kit)
run_expect("fmt --stdout broken.kit" 1 ""
  ${KIT_SELF} fmt --stdout ${FMT}/broken.kit)
file(MD5 ${FMT}/broken.kit md5_now)
if(NOT md5_now STREQUAL broken_md5)
  message(FATAL_ERROR "fmt rewrote broken.kit")
endif()

# usage errors: exit 2
execute_process(COMMAND ${KIT_SELF} fmt --bogus
                OUTPUT_VARIABLE bogus_out ERROR_VARIABLE bogus_err RESULT_VARIABLE bogus_rc)
if(NOT bogus_rc EQUAL 2 OR NOT bogus_err MATCHES "error: unknown option '--bogus'")
  message(FATAL_ERROR "fmt --bogus: rc=${bogus_rc}\n${bogus_err}")
endif()
run_expect("fmt --stdout --check" 2 ""
  ${KIT_SELF} fmt --stdout --check ${FMT}/dirty.kit)

# Semantic fixes use the surrounding project, including imports from unopened files.
set(FIX ${FMT}/fix_project)
file(MAKE_DIRECTORY "${FIX}/src")
file(WRITE "${FIX}/kit.toml" "[module]\nname = \"fmt-fixture\"\nkind = \"app\"\n")
file(WRITE "${FIX}/src/Lib.kit" "package lib\n\nclass Unused\n")
set(fix_file "${FIX}/src/Main.kit")
file(WRITE "${fix_file}" [=[
import lib.Unused

fun   clean(x:Int):Int{
val unused=1
val asserted=x!!
return x as Int+asserted
}
]=])
file(MD5 "${fix_file}" fix_md5)
set(fixed_text [=[
fun clean(x: Int): Int {
    val _unused = 1
    val asserted = x
    return x + asserted
}
]=])
run_expect("fmt --fix --stdout" 0 "${fixed_text}"
  ${KIT_SELF} fmt --fix --stdout "${fix_file}")
run_match("fmt --fix --diff" 0
  "--- a/.*Main\\.kit\n\\+\\+\\+ b/.*Main\\.kit\n@@ .*\n-import lib\\.Unused\n.*\\+    val _unused = 1"
  ${KIT_SELF} fmt --fix --diff "${fix_file}")
run_match("fmt --fix --check before fixes" 1 "Main\\.kit\n$"
  ${KIT_SELF} fmt --fix --check "${fix_file}")
file(MD5 "${fix_file}" md5_now)
if(NOT md5_now STREQUAL fix_md5)
  message(FATAL_ERROR "fmt --fix in a reporting mode rewrote Main.kit")
endif()

run_expect("fmt --fix in place" 0 ""
  ${KIT_SELF} fmt --fix "${fix_file}")
file(READ "${fix_file}" fixed_on_disk)
if(NOT fixed_on_disk STREQUAL fixed_text)
  message(FATAL_ERROR "fmt --fix in place wrote unexpected text:\n${fixed_on_disk}")
endif()
run_expect("fmt --fix --check after fixes" 0 ""
  ${KIT_SELF} fmt --fix --check "${fix_file}")

file(WRITE "${FMT}/fix_stdin.txt" [=[
fun   clean(x:Int):Int{
val unused=1
val asserted=x!!
return x as Int+asserted
}
]=])
foreach(mode IN ITEMS "" "--check" "--stdout")
  execute_process(COMMAND ${KIT_SELF} fmt --fix --stdin ${mode}
                  WORKING_DIRECTORY "${FMT}" INPUT_FILE "${FMT}/fix_stdin.txt"
                  OUTPUT_VARIABLE fix_out ERROR_VARIABLE fix_err RESULT_VARIABLE fix_rc)
  if(mode STREQUAL "")
    set(expected_rc 0)
    set(expected_out "${fixed_text}")
  elseif(mode STREQUAL "--check")
    set(expected_rc 1)
    set(expected_out "<stdin>\n")
  else()
    set(expected_rc 2)
    set(expected_out "")
  endif()
  if(NOT fix_rc EQUAL expected_rc OR NOT fix_out STREQUAL expected_out)
    message(FATAL_ERROR "fmt --fix --stdin ${mode}: rc=${fix_rc}\n${fix_out}\n${fix_err}")
  endif()
endforeach()

file(COPY_FILE "${FMT}/fix_stdin.txt" "${FMT}/spacing.kit")
run_expect("plain fmt in place leaves semantic issues intact" 0 ""
  ${KIT_SELF} fmt "${FMT}/spacing.kit")
file(READ "${FMT}/spacing.kit" spacing_text)
set(expected_spacing [=[
fun clean(x: Int): Int {
    val unused = 1
    val asserted = x!!
    return x as Int + asserted
}
]=])
if(NOT spacing_text STREQUAL expected_spacing)
  message(FATAL_ERROR "plain fmt changed more than spacing:\n${spacing_text}")
endif()

run_expect("fmt --fix broken.kit" 1 ""
  ${KIT_SELF} fmt --fix "${FMT}/broken.kit")
file(MD5 "${FMT}/broken.kit" md5_now)
if(NOT md5_now STREQUAL broken_md5)
  message(FATAL_ERROR "fmt --fix rewrote broken.kit")
endif()

# 3d. lsp (framed JSON-RPC over real stdin and stdout)
set(LSP ${WORK}/lsp_work)
file(MAKE_DIRECTORY "${LSP}")
set(lsp_sample [=[error object Boom
/// Returns a number 😀.
fun  run(): Boom!Int = 7

fun main() {
    val value = try! run()
    println(value)
}
]=])
file(WRITE "${LSP}/sample.kit" "${lsp_sample}")
set(lsp_uri "file://${LSP}/sample.kit")
string(REPLACE " " "%20" lsp_uri "${lsp_uri}")
string(REPLACE "\n" "\\n" lsp_sample_json "${lsp_sample}")

set(lsp_requests "${LSP}/requests.lsp")
file(WRITE "${lsp_requests}" "")
function(lsp_frame payload)
  string(CONFIGURE "${payload}" json @ONLY)
  string(LENGTH "${json}" length)
  file(APPEND "${lsp_requests}" "Content-Length: ${length}\r\n\r\n${json}")
endfunction()

lsp_frame([=[{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}]=])
lsp_frame([=[{"jsonrpc":"2.0","method":"initialized","params":{}}]=])
lsp_frame([=[{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"@lsp_uri@","languageId":"kit","version":1,"text":"@lsp_sample_json@"}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":2,"method":"textDocument/hover","params":{"textDocument":{"uri":"@lsp_uri@"},"position":{"line":2,"character":5}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":3,"method":"textDocument/documentSymbol","params":{"textDocument":{"uri":"@lsp_uri@"}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":4,"method":"textDocument/formatting","params":{"textDocument":{"uri":"@lsp_uri@"},"options":{"tabSize":4,"insertSpaces":true}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":5,"method":"textDocument/codeLens","params":{"textDocument":{"uri":"@lsp_uri@"}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":6,"method":"textDocument/inlayHint","params":{"textDocument":{"uri":"@lsp_uri@"},"range":{"start":{"line":5,"character":0},"end":{"line":6,"character":0}}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":7,"method":"textDocument/references","params":{"textDocument":{"uri":"@lsp_uri@"},"position":{"line":5,"character":21},"context":{"includeDeclaration":true}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":8,"method":"textDocument/prepareRename","params":{"textDocument":{"uri":"@lsp_uri@"},"position":{"line":5,"character":21}}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":9,"method":"textDocument/rename","params":{"textDocument":{"uri":"@lsp_uri@"},"position":{"line":5,"character":21},"newName":"number"}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":10,"method":"textDocument/rename","params":{"textDocument":{"uri":"@lsp_uri@"},"position":{"line":5,"character":21},"newName":"fun"}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":11,"method":"workspace/symbol","params":{"query":"MAI"}}]=])
lsp_frame([=[{"jsonrpc":"2.0","id":12,"method":"shutdown"}]=])
lsp_frame([=[{"jsonrpc":"2.0","method":"exit"}]=])

execute_process(COMMAND ${KIT_SELF} lsp
                INPUT_FILE "${lsp_requests}"
                OUTPUT_VARIABLE lsp_out ERROR_VARIABLE lsp_err RESULT_VARIABLE lsp_rc)
if(NOT lsp_rc STREQUAL "0" OR NOT lsp_err STREQUAL "")
  message(FATAL_ERROR "lsp stdio: rc=${lsp_rc}\nstderr:\n${lsp_err}\nstdout:\n${lsp_out}")
endif()

# Consume every frame by its advertised byte length, including the UTF-8 reply.
# execute_process may normalize CRLF to LF when capturing stdout.
function(lsp_read_frame out_var)
  if(NOT lsp_out MATCHES "^Content-Length: ([0-9]+)\r?\n\r?\n")
    message(FATAL_ERROR "lsp stdio: expected a frame header in:\n${lsp_out}")
  endif()
  set(length "${CMAKE_MATCH_1}")
  string(LENGTH "${CMAKE_MATCH_0}" start)
  math(EXPR end "${start} + ${length}")
  string(LENGTH "${lsp_out}" remaining)
  if(end GREATER remaining)
    message(FATAL_ERROR "lsp stdio: truncated frame in:\n${lsp_out}")
  endif()
  string(SUBSTRING "${lsp_out}" ${start} ${length} json)
  string(SUBSTRING "${lsp_out}" ${end} -1 rest)
  string(JSON version GET "${json}" jsonrpc)
  if(NOT version STREQUAL "2.0")
    message(FATAL_ERROR "lsp stdio: invalid response envelope:\n${json}")
  endif()
  set(${out_var} "${json}" PARENT_SCOPE)
  set(lsp_out "${rest}" PARENT_SCOPE)
endfunction()

function(lsp_expect_field json expected)
  string(JSON actual GET "${json}" ${ARGN})
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "lsp stdio: expected ${ARGN} = '${expected}', got '${actual}' in:\n${json}")
  endif()
endfunction()

lsp_read_frame(lsp_init)
lsp_expect_field("${lsp_init}" 1 id)
lsp_expect_field("${lsp_init}" kit result serverInfo name)
lsp_expect_field("${lsp_init}" ON result capabilities hoverProvider)
foreach(provider IN ITEMS referencesProvider inlayHintProvider typeDefinitionProvider
                          implementationProvider workspaceSymbolProvider)
  lsp_expect_field("${lsp_init}" ON result capabilities ${provider})
endforeach()
lsp_expect_field("${lsp_init}" "." result capabilities completionProvider triggerCharacters 0)
lsp_expect_field("${lsp_init}" "," result capabilities signatureHelpProvider triggerCharacters 1)
lsp_expect_field("${lsp_init}" ON result capabilities renameProvider prepareProvider)
lsp_expect_field("${lsp_init}" OFF result capabilities codeLensProvider resolveProvider)
lsp_expect_field("${lsp_init}" quickfix result capabilities codeActionProvider codeActionKinds 0)

lsp_read_frame(lsp_diagnostics)
lsp_expect_field("${lsp_diagnostics}" textDocument/publishDiagnostics method)
lsp_expect_field("${lsp_diagnostics}" "${lsp_uri}" params uri)
string(JSON lsp_diag_count LENGTH "${lsp_diagnostics}" params diagnostics)
if(NOT lsp_diag_count EQUAL 0)
  message(FATAL_ERROR "lsp stdio: expected empty diagnostics:\n${lsp_diagnostics}")
endif()

lsp_read_frame(lsp_hover)
lsp_expect_field("${lsp_hover}" 2 id)
lsp_expect_field("${lsp_hover}" markdown result contents kind)
lsp_expect_field("${lsp_hover}" "```kit\nfun run(): Boom!Int\n```\n\nPossible effects: `none`\n\nReturns a number 😀." result contents value)

lsp_read_frame(lsp_symbols)
lsp_expect_field("${lsp_symbols}" 3 id)
lsp_expect_field("${lsp_symbols}" Boom result 0 name)
lsp_expect_field("${lsp_symbols}" run result 1 name)
lsp_expect_field("${lsp_symbols}" 12 result 1 kind)

lsp_read_frame(lsp_format)
lsp_expect_field("${lsp_format}" 4 id)
string(JSON lsp_edit_count LENGTH "${lsp_format}" result)
if(NOT lsp_edit_count EQUAL 1)
  message(FATAL_ERROR "lsp stdio: expected one formatting edit:\n${lsp_format}")
endif()
lsp_expect_field("${lsp_format}" 0 result 0 range start line)
lsp_expect_field("${lsp_format}" 0 result 0 range start character)
lsp_expect_field("${lsp_format}" 8 result 0 range end line)
lsp_expect_field("${lsp_format}" 0 result 0 range end character)
string(REPLACE "fun  run" "fun run" lsp_formatted "${lsp_sample}")
lsp_expect_field("${lsp_format}" "${lsp_formatted}" result 0 newText)

lsp_read_frame(lsp_lenses)
lsp_expect_field("${lsp_lenses}" 5 id)
lsp_expect_field("${lsp_lenses}" kit.runFile result 0 command command)
lsp_expect_field("${lsp_lenses}" "${lsp_uri}" result 0 command arguments 0)
lsp_expect_field("${lsp_lenses}" main result 0 command arguments 1)
lsp_expect_field("${lsp_lenses}" 4 result 0 range start line)

lsp_read_frame(lsp_hints)
lsp_expect_field("${lsp_hints}" 6 id)
lsp_expect_field("${lsp_hints}" ": Int" result 0 label)
lsp_expect_field("${lsp_hints}" 5 result 0 position line)
lsp_expect_field("${lsp_hints}" 13 result 0 position character)

lsp_read_frame(lsp_refs)
lsp_expect_field("${lsp_refs}" 7 id)
lsp_expect_field("${lsp_refs}" "${lsp_uri}" result 0 uri)
lsp_expect_field("${lsp_refs}" 2 result 0 range start line)
lsp_expect_field("${lsp_refs}" "${lsp_uri}" result 1 uri)
lsp_expect_field("${lsp_refs}" 5 result 1 range start line)

lsp_read_frame(lsp_prepare)
lsp_expect_field("${lsp_prepare}" 8 id)
lsp_expect_field("${lsp_prepare}" run result placeholder)
lsp_expect_field("${lsp_prepare}" 21 result range start character)
lsp_expect_field("${lsp_prepare}" 24 result range end character)

lsp_read_frame(lsp_rename)
lsp_expect_field("${lsp_rename}" 9 id)
foreach(edit RANGE 0 1)
  lsp_expect_field("${lsp_rename}" number result changes "${lsp_uri}" ${edit} newText)
endforeach()
lsp_expect_field("${lsp_rename}" 2 result changes "${lsp_uri}" 0 range start line)
lsp_expect_field("${lsp_rename}" 5 result changes "${lsp_uri}" 1 range start line)

lsp_read_frame(lsp_refused)
lsp_expect_field("${lsp_refused}" 10 id)
lsp_expect_field("${lsp_refused}" -32602 error code)
lsp_expect_field("${lsp_refused}" "invalid identifier 'fun'" error message)

lsp_read_frame(lsp_workspace)
lsp_expect_field("${lsp_workspace}" 11 id)
lsp_expect_field("${lsp_workspace}" main result 0 name)
lsp_expect_field("${lsp_workspace}" "${lsp_uri}" result 0 location uri)

lsp_read_frame(lsp_shutdown)
lsp_expect_field("${lsp_shutdown}" 12 id)
string(JSON lsp_shutdown_type TYPE "${lsp_shutdown}" result)
if(NOT lsp_shutdown_type STREQUAL "NULL" OR NOT lsp_out STREQUAL "")
  message(FATAL_ERROR "lsp stdio: unexpected shutdown response or trailing output:\n${lsp_shutdown}${lsp_out}")
endif()

run_expect("lsp --bogus" 2 ""
  ${KIT_SELF} lsp --bogus)

# 3e. doc, query, and refactor
function(m4_capture label expected_rc out_var)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc STREQUAL "${expected_rc}")
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

function(m4_expect_json label json expected)
  string(JSON actual ERROR_VARIABLE json_error GET "${json}" ${ARGN})
  if(json_error OR NOT actual STREQUAL "${expected}")
    message(FATAL_ERROR "${label}: expected ${ARGN} = '${expected}', got '${actual}' (${json_error}) in:\n${json}")
  endif()
endfunction()

function(m4_expect_unchanged label file md5)
  file(MD5 "${file}" now)
  if(NOT now STREQUAL md5)
    message(FATAL_ERROR "${label}: ${file} was rewritten")
  endif()
endfunction()

run_match("doc kit.collection" 0 "trait List<T>" ${KIT_SELF} doc kit.collection)
run_match("doc kit.collection.List" 0 "fun size\\(\\): Int" ${KIT_SELF} doc kit.collection.List)
m4_capture("doc kit.collection.List.size --json" 0 out ${KIT_SELF} doc kit.collection.List.size --json)
m4_expect_json("doc kit.collection.List.size" "${out}" ON ok)
m4_expect_json("doc kit.collection.List.size" "${out}" "fun size(): Int" items 0 signature)
m4_expect_json("doc kit.collection.List.size" "${out}" "trait List<T>" items 0 containerSignature)

set(M4 ${WORK}/m4_proj)
set(M4_LIB "${M4}/src/lib/Greeter.kit")
set(M4_MAIN "${M4}/src/Main.kit")
file(MAKE_DIRECTORY "${M4}/src/lib")
file(WRITE "${M4}/kit.toml" "[module]\nname = \"m4-fixture\"\nkind = \"app\"\n")
file(WRITE "${M4_LIB}" [==[
package lib

/// Greets people.
trait Greeter {
    /// The greeting for a name.
    fun greet(name: String): String
}

private fun secret(): Int = 7

/// Picks a number.
fun pick(n: Int): Int = n + secret()

/// Picks a string.
fun pick(s: String): String = s

fun unused(): Int = 0
]==])
# The FILE:LINE:COL targets below depend on this layout.
file(WRITE "${M4_MAIN}" [==[
import lib.pick
import lib.unused
import lib.Greeter

/// The friendly one.
class Friendly(val mark: String) : Greeter {
    override fun greet(name: String): String = pick("hi ") + name + mark
}

error object Zero

fun failIfZero(n: Int): !Int {
    if (n == 0) return Zero
    return n
}

fun welcome(who: Greeter): String = who.greet("kit")

fun main() {
    val friend = Friendly("!")
    println(welcome(friend))
    val safe = try failIfZero(pick(1)) catch { is Zero -> 0 }
    println("$safe")
}
]==])
run_match("check m4_proj" 0 "ok\n" ${KIT_SELF} check ${M4})

# kit doc
m4_capture("doc overview" 0 out ${KIT_SELF} doc --path ${M4})
foreach(part IN ITEMS "package lib" "trait Greeter" "class Friendly" "fun welcome")
  if(NOT out MATCHES "${part}")
    message(FATAL_ERROR "doc overview: missing '${part}':\n${out}")
  endif()
endforeach()
run_match("doc lib.Greeter" 0 "Greets people\\..*Methods:.*fun greet\\(name: String\\): String"
  ${KIT_SELF} doc --path ${M4} lib.Greeter)
m4_capture("doc lib.Greeter.greet --json" 0 out ${KIT_SELF} doc --path ${M4} lib.Greeter.greet --json)
m4_expect_json("doc greet" "${out}" ON ok)
m4_expect_json("doc greet" "${out}" "fun greet(name: String): String" items 0 signature)
m4_expect_json("doc greet" "${out}" "The greeting for a name." items 0 doc)
m4_expect_json("doc greet" "${out}" "trait Greeter" items 0 containerSignature)
m4_capture("doc lib" 0 out ${KIT_SELF} doc --path ${M4} lib)
if(NOT out MATCHES "fun pick\\(n: Int\\): Int" OR out MATCHES "secret")
  message(FATAL_ERROR "doc lib: private declarations must be hidden:\n${out}")
endif()
run_match("doc lib --all" 0 "private fun secret\\(\\): Int" ${KIT_SELF} doc --path ${M4} lib --all)
run_expect("doc NoSuchThing" 1 "" ${KIT_SELF} doc --path ${M4} NoSuchThing)
m4_capture("doc NoSuchThing --json" 1 out ${KIT_SELF} doc --path ${M4} NoSuchThing --json)
m4_expect_json("doc NoSuchThing" "${out}" OFF ok)
run_expect("doc --bogus" 2 "" ${KIT_SELF} doc --bogus)

# kit query: symbol targets take --path, FILE:LINE:COL targets find the project from the file
run_match("query symbols class" 0 "class +Friendly " ${KIT_SELF} query symbols --path ${M4})
run_match("query symbols trait" 0 "trait +lib\\.Greeter " ${KIT_SELF} query symbols --path ${M4})
m4_capture("query symbols Friend --json" 0 out ${KIT_SELF} query symbols Friend --path ${M4} --json)
m4_expect_json("query symbols" "${out}" ON ok)
m4_expect_json("query symbols" "${out}" Friendly symbols 0 name)
string(JSON count LENGTH "${out}" symbols)
if(NOT count EQUAL 1)
  message(FATAL_ERROR "query symbols Friend: expected one symbol:\n${out}")
endif()
run_match("query symbols outline" 0 "trait +Greeter .*method +greet " ${KIT_SELF} query symbols --path ${M4_LIB})

run_match("query def lib.Greeter" 0 "Greeter\\.kit:4:7: trait lib\\.Greeter\n"
  ${KIT_SELF} query def lib.Greeter --path ${M4})
run_match("query def position" 0 "Greeter\\.kit:6:9: method lib\\.Greeter\\.greet\n"
  ${KIT_SELF} query def ${M4_MAIN}:17:41)
m4_capture("query def --json" 0 out ${KIT_SELF} query def ${M4_MAIN}:21:13 --json)
m4_expect_json("query def" "${out}" welcome definition name)
m4_expect_json("query def" "${out}" 17 definition line)

run_match("query refs name" 0 "Greeter\\.kit:6:9 +decl "
  ${KIT_SELF} query refs lib.Greeter.greet --include-decl --path ${M4})
run_match("query refs position" 0 "Main\\.kit:17:41 +read " ${KIT_SELF} query refs ${M4_LIB}:6:9 --include-decl)
m4_capture("query refs --json" 0 out ${KIT_SELF} query refs welcome --include-decl --path ${M4} --json)
m4_expect_json("query refs" "${out}" 17 references 0 line)
m4_expect_json("query refs" "${out}" ON references 0 isDecl)
m4_expect_json("query refs" "${out}" 21 references 1 line)
m4_expect_json("query refs" "${out}" OFF references 1 isDecl)

run_match("query callers name" 0 "Main\\.kit:21:13 +function +main " ${KIT_SELF} query callers welcome --path ${M4})
run_match("query callers position" 0 "Main\\.kit:21:13 +function +main " ${KIT_SELF} query callers ${M4_MAIN}:17:5)
m4_capture("query callers --json" 0 out ${KIT_SELF} query callers lib.Greeter.greet --path ${M4} --json)
m4_expect_json("query callers" "${out}" welcome callers 0 callerName)
m4_expect_json("query callers" "${out}" 17 callers 0 line)
m4_expect_json("query callers" "${out}" 41 callers 0 col)

# Effects use the checked overload at the call site and the full linked project.
run_match("query effects overload" 0 "lib.pick: none" ${KIT_SELF} query effects ${M4_MAIN}:22:33)
m4_capture("query effects dispatch" 0 out ${KIT_SELF} query effects welcome --path ${M4} --explain --json)
m4_expect_json("query effects dispatch" "${out}" welcome symbol name)
string(JSON dispatch_check GET "${out}" explanations trap)
if(NOT dispatch_check MATCHES "call.iface")
  message(FATAL_ERROR "missing dispatch check in ${out}")
endif()
m4_capture("query effects class" 1 out ${KIT_SELF} query effects Friendly --path ${M4} --json)
m4_expect_json("query effects class" "${out}" OFF ok)

set(EFFECTS_SOURCE "${WORK}/effects.kit")
file(WRITE "${EFFECTS_SOURCE}" [==[
fun <T> identity(value: T): T = value
class Counter(var n: Int, val callback: () -> Int) {
    val value: Int get() = n
    val next: Int get() = bump()
    fun bump(): Int {
        n++
        return n
    }
    val direct: Int get() { n = 0; return n }
    val unknown: Int get() = callback()
}
error object Oops
fun main(): Oops!Int = 42
]==])
run_match("query fallible body" 0 "main: none" ${KIT_SELF} query effects main --path ${EFFECTS_SOURCE})
run_match("query generic effects" 0 "identity: none" ${KIT_SELF} query effects identity --path ${EFFECTS_SOURCE})
m4_capture("query getter effects" 0 out ${KIT_SELF} query effects Counter.next --path ${EFFECTS_SOURCE} --json)
m4_expect_json("query getter effects" "${out}" write effects 0)
run_match("query effect explanation" 0 "write: .*Counter::bump -> .*field.store.i32"
  ${KIT_SELF} query effects Counter.next --path ${EFFECTS_SOURCE} --explain)
m4_capture("query effect explanations" 0 out ${KIT_SELF} query effects Counter.next --path ${EFFECTS_SOURCE} --explain --json)
string(JSON write_reason GET "${out}" explanations write)
if(NOT write_reason MATCHES "Counter::bump -> .*field.store.i32")
  message(FATAL_ERROR "missing write explanation in ${out}")
endif()
m4_capture("query pure explanation" 0 out ${KIT_SELF} query effects identity --path ${EFFECTS_SOURCE} --explain --json)
string(JSON reason_count LENGTH "${out}" explanations)
if(NOT reason_count EQUAL 0)
  message(FATAL_ERROR "unexpected explanations in ${out}")
endif()
m4_capture("getter diagnostics" 0 out ${KIT_SELF} query diagnostics --path ${EFFECTS_SOURCE} --json)
string(JSON getter_count LENGTH "${out}" diagnostics)
if(NOT getter_count EQUAL 2)
  message(FATAL_ERROR "expected warnings only for direct and transitive stores:\n${out}")
endif()
m4_expect_json("getter warning" "${out}" getter-writes diagnostics 0 code)
m4_expect_json("transitive store" "${out}" 4 diagnostics 0 line)
m4_expect_json("direct store" "${out}" 9 diagnostics 1 line)

run_match("query impls name" 0 "class +Friendly " ${KIT_SELF} query impls lib.Greeter --path ${M4})
run_match("query impls position" 0 "method +Friendly\\.greet " ${KIT_SELF} query impls ${M4_LIB}:6:9)
m4_capture("query impls --json" 0 out ${KIT_SELF} query impls lib.Greeter --path ${M4} --json)
m4_expect_json("query impls" "${out}" Friendly implementations 0 name)

run_match("query type position" 0 "signature: val friend: Friendly\n" ${KIT_SELF} query type ${M4_MAIN}:21:21)
run_match("query type name" 0 "signature: fun failIfZero\\(n: Int\\): Zero!Int\n.*errors: +Zero\n"
  ${KIT_SELF} query type failIfZero --path ${M4})
m4_capture("query type --json" 0 out ${KIT_SELF} query type ${M4_MAIN}:22:20 --json)
m4_expect_json("query type" "${out}" Zero type errorSet)
m4_capture("query type local --json" 0 out ${KIT_SELF} query type ${M4_MAIN}:21:21 --json)
m4_expect_json("query type local" "${out}" Friendly type typeDefinition name)

# kit query diagnostics: read-only errors and analysis warnings with codes.
# Main.kit imports lib.unused without using it.
m4_capture("query diagnostics text" 0 out ${KIT_SELF} query diagnostics --path ${M4})
if(NOT out MATCHES "Main\\.kit:2:1: warning: Remove unused import 'lib\\.unused' \\[unused-import\\]")
  message(FATAL_ERROR "query diagnostics text: unexpected output:\n${out}")
endif()
m4_capture("query diagnostics --json" 0 out ${KIT_SELF} query diagnostics --path ${M4} --json)
m4_expect_json("query diagnostics" "${out}" ON ok)
string(JSON diag_count LENGTH "${out}" diagnostics)
if(NOT diag_count EQUAL 1)
  message(FATAL_ERROR "query diagnostics: expected one warning:\n${out}")
endif()
m4_expect_json("query diagnostics" "${out}" warning diagnostics 0 severity)
m4_expect_json("query diagnostics" "${out}" unused-import diagnostics 0 code)
m4_expect_json("query diagnostics" "${out}" 2 diagnostics 0 line)
m4_capture("query diagnostics error" 1 out
  ${KIT_SELF} query diagnostics --path ${SRC_DIR}/tests/data/type_error.kit)
if(NOT out MATCHES "type_error\\.kit:3:14: error: ")
  message(FATAL_ERROR "query diagnostics error: unexpected output:\n${out}")
endif()
m4_capture("query diagnostics error --json" 1 out
  ${KIT_SELF} query diagnostics --path ${SRC_DIR}/tests/data/type_error.kit --json)
m4_expect_json("query diagnostics error" "${out}" OFF ok)
m4_expect_json("query diagnostics error" "${out}" error diagnostics 0 severity)

run_expect("query def missing" 1 "" ${KIT_SELF} query def NoSuchThing --path ${M4})
run_expect("query def ambiguous" 1 "" ${KIT_SELF} query def pick --path ${M4})
m4_capture("query def missing --json" 1 out ${KIT_SELF} query def NoSuchThing --path ${M4} --json)
m4_expect_json("query def missing" "${out}" OFF ok)
run_expect("query bogus" 2 "" ${KIT_SELF} query bogus Friendly --path ${M4})

# kit refactor: the previews and refusals leave every file alone
file(MD5 "${M4_LIB}" lib_md5)
file(MD5 "${M4_MAIN}" main_md5)
m4_capture("rename --diff" 0 out ${KIT_SELF} refactor rename lib.Greeter.greet salute --path ${M4} --diff)
foreach(part IN ITEMS "--- a/[^\n]*Greeter\\.kit\n\\+\\+\\+ b/" "--- a/[^\n]*Main\\.kit\n\\+\\+\\+ b/"
                      "\n\\+    fun salute\\(name: String\\): String" "who\\.salute")
  if(NOT out MATCHES "${part}")
    message(FATAL_ERROR "rename --diff: missing '${part}':\n${out}")
  endif()
endforeach()
m4_capture("rename --check" 1 out ${KIT_SELF} refactor rename lib.Greeter.greet salute --path ${M4} --check)
if(NOT out MATCHES "Greeter\\.kit\n" OR NOT out MATCHES "Main\\.kit\n")
  message(FATAL_ERROR "rename --check: expected both files:\n${out}")
endif()
m4_capture("rename --check --json" 1 out
  ${KIT_SELF} refactor rename lib.Greeter.greet salute --path ${M4} --check --json)
m4_expect_json("rename --check --json" "${out}" ON ok)
m4_expect_json("rename --check --json" "${out}" 2 changed)
m4_expect_json("rename --check --json" "${out}" OFF applied)
run_expect("rename to a keyword" 1 "" ${KIT_SELF} refactor rename lib.Greeter.greet fun --path ${M4})
m4_expect_unchanged("rename previews and refusal" "${M4_LIB}" ${lib_md5})
m4_expect_unchanged("rename previews and refusal" "${M4_MAIN}" ${main_md5})

run_match("rename" 0 "updated [^\n]*\\.kit" ${KIT_SELF} refactor rename lib.Greeter.greet salute --path ${M4})
file(READ "${M4_LIB}" lib_text)
file(READ "${M4_MAIN}" main_text)
if(NOT lib_text MATCHES "fun salute\\(" OR NOT main_text MATCHES "override fun salute\\("
   OR NOT main_text MATCHES "who\\.salute\\(")
  message(FATAL_ERROR "rename did not update both files:\n${lib_text}\n${main_text}")
endif()
run_match("check after rename" 0 "ok\n" ${KIT_SELF} check ${M4})

file(MD5 "${M4_MAIN}" main_md5)
run_match("organize-imports --check before" 1 "Main\\.kit\n$" ${KIT_SELF} refactor organize-imports --check ${M4})
m4_expect_unchanged("organize-imports --check" "${M4_MAIN}" ${main_md5})
run_match("organize-imports" 0 "updated [^\n]*Main\\.kit" ${KIT_SELF} refactor organize-imports ${M4})
file(READ "${M4_MAIN}" main_text)
if(NOT main_text MATCHES "^import lib\\.Greeter\nimport lib\\.pick\n\n" OR main_text MATCHES "lib\\.unused")
  message(FATAL_ERROR "organize-imports: unexpected imports:\n${main_text}")
endif()
run_expect("organize-imports --check after" 0 "" ${KIT_SELF} refactor organize-imports --check ${M4})
run_match("check after organize-imports" 0 "ok\n" ${KIT_SELF} check ${M4})

set(M4_STUB "${WORK}/m4_stub/Incomplete.kit")
file(MAKE_DIRECTORY "${WORK}/m4_stub")
file(WRITE "${M4_STUB}" [==[import kit.core.*
trait Greeter {
    fun greet(name: String): String
}

class Silent : Greeter {
}

fun main() {}
]==])
file(MD5 "${M4_STUB}" stub_md5)
run_expect("check before stub-trait" 1 "" ${KIT_SELF} check ${M4_STUB})
run_match("stub-trait --diff" 0 "\n\\+ +override fun greet\\(name: String\\): String"
  ${KIT_SELF} refactor stub-trait Silent --path ${M4_STUB} --diff)
m4_expect_unchanged("stub-trait --diff" "${M4_STUB}" ${stub_md5})
run_match("stub-trait" 0 "updated [^\n]*Incomplete\\.kit" ${KIT_SELF} refactor stub-trait Silent --path ${M4_STUB})
run_match("check after stub-trait" 0 "ok\n" ${KIT_SELF} check ${M4_STUB})

# As run_match, for what a command reports on stderr.
function(run_match_error label expected_rc regex)
  execute_process(COMMAND ${ARGN}
                  OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
  if(NOT rc EQUAL ${expected_rc})
    message(FATAL_ERROR "${label}: expected exit ${expected_rc}, got ${rc}\nstderr:\n${err}\nstdout:\n${out}")
  endif()
  if(NOT err MATCHES "${regex}")
    message(FATAL_ERROR "${label}: stderr did not match '${regex}'\n--- got ---\n${err}\n--- stdout ---\n${out}")
  endif()
endfunction()

# Edition 2025 sources, where Byte was signed: diagnosed, then migrated project by project.
set(BYTES "${WORK}/bytes/app")
set(BYTES_LIB_DIR "${WORK}/bytes/lib")
set(BYTES_MAIN "${BYTES}/src/Main.kit")
set(BYTES_LIB "${BYTES_LIB_DIR}/src/Bytes.kit")
function(write_bytes_manifests edition)
  file(WRITE "${BYTES_LIB_DIR}/kit.toml"
    "[module]\nname = \"lib\"\nkind = \"library\"\nedition = \"${edition}\"\n")
  file(WRITE "${BYTES}/kit.toml" "[module]\nname = \"bytes-app\"\nkind = \"app\"\nedition = \"${edition}\"\n"
    "[dependencies]\nlib = { path = \"../lib\" }\n")
endfunction()
write_bytes_manifests(2025)
file(WRITE "${BYTES_LIB}" "package bytes\nfun raw(): Byte = 0xff.toByte()\n")
file(WRITE "${BYTES_MAIN}" [==[
import bytes.raw

class Label { fun toByte(): String = "Byte.toByte()" }
fun main() {
    val negative: Byte = -5
    val n: Byte = 0x80.toByte() // Byte
    println("$negative $n ${0xff.toByte()}")
    println(raw())
    println(Label().toByte())
}
]==])
file(WRITE "${BYTES}/test/Own.kit" "fun sample(n: Byte): Byte = n\n")
file(MD5 "${BYTES_MAIN}" bytes_md5)
file(MD5 "${BYTES_LIB}" lib_md5)
run_match_error("signed-bytes diagnostic" 1 "'Byte' changed from signed Int8 to unsigned UInt8" ${KIT_SELF} check ${BYTES})
run_match_error("signed-bytes toByte diagnostic" 1 "'toByte\\(\\)' changed from signed toInt8\\(\\)"
  ${KIT_SELF} check ${BYTES})
run_match("signed-bytes --diff" 0 "\\+ +val n: Int8 = 0x80.toInt8\\(\\) // Byte"
  ${KIT_SELF} refactor signed-bytes --path ${BYTES} --diff)
m4_capture("signed-bytes --check" 1 out ${KIT_SELF} refactor signed-bytes --path ${BYTES} --check --json)
m4_expect_json("signed-bytes" "${out}" 2 changed)
m4_expect_json("signed-bytes" "${out}" OFF applied)
m4_expect_unchanged("signed-bytes preview" "${BYTES_MAIN}" ${bytes_md5})
run_match("signed-bytes" 0 "updated [^\n]*Main\\.kit" ${KIT_SELF} refactor signed-bytes --path ${BYTES})
m4_expect_unchanged("signed-bytes dependency" "${BYTES_LIB}" ${lib_md5})
run_expect("signed-bytes after" 0 "" ${KIT_SELF} refactor signed-bytes --path ${BYTES} --check)
run_match_error("signed-bytes dependency diagnostic" 1 "Bytes\\.kit:2:[0-9]+: error: 'Byte' changed" ${KIT_SELF} check ${BYTES})
run_match("signed-bytes on the dependency" 0 "updated [^\n]*Bytes\\.kit"
  ${KIT_SELF} refactor signed-bytes --path ${BYTES_LIB_DIR})
# Negative values, 0x80 and 0xff keep their signed meaning, in edition 2025 and in 2026.
set(BYTES_OUT "-5 -128 -1\n-1\nByte.toByte()\n")
run_expect("signed-bytes run" 0 "${BYTES_OUT}" ${KIT_SELF} run ${BYTES})
write_bytes_manifests(2026)
run_expect("signed-bytes run 2026" 0 "${BYTES_OUT}" ${KIT_SELF} run ${BYTES})
run_match_error("signed-bytes in 2026" 1 "'Byte' already means UInt8" ${KIT_SELF} refactor signed-bytes --path ${BYTES})
run_match("doc UByte" 0 "kit\\.core\\.UInt8" ${KIT_SELF} doc UByte)

# 4. build (executables, .klib, --image-only)
run_expect("build fib_self" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/examples/fib.kit -o ${WORK}/fib_self)
run_expect("run fib_self 20" 0 "6765\n"
  ${WORK}/fib_self 20)

# Standalone builds prune even recursive dead code. Debug images still support
# alternate entries. The live path uses a global initializer and a closure.
file(WRITE ${WORK}/shake.kit [=[
fun unusedTreeShakeProbe(n: Int): Int = if (n == 0) 7 else unusedTreeShakeProbe(n - 1)
fun seed(): Int = 40
val base: Int = seed()
fun apply(f: (Int) -> Int): Int = f(base)
trait Step {
    fun next(n: Int): Int
    fun unusedTraitProbe(): Int
}
class Increment : Step {
    override fun next(n: Int): Int = n + 2
    override fun unusedTraitProbe(): Int = 99
}
fun advance(step: Step, n: Int): Int = step.next(n)
fun main(): Int = apply { n -> advance(Increment(), n) }
]=])
# Globals in one file share a lazy initializer. Use a separate file so the
# unused initializer is independent of base.
file(WRITE ${WORK}/unused.kit [=[
fun unusedSeedProbe(): Int = 37
val unusedGlobalProbe: Int = unusedSeedProbe()
]=])
run_expect("build shaken program" 0 ""
  ${KIT_SELF} build ${WORK}/shake.kit ${WORK}/unused.kit -o ${WORK}/shake)
run_expect("run shaken program" 0 "42\n" ${WORK}/shake)
file(STRINGS ${WORK}/shake dead REGEX "unused(TreeShake|Trait|Global|Seed)Probe")
if(dead)
  message(FATAL_ERROR "unreachable declaration retained in executable: ${dead}")
endif()
run_expect("build debug image" 0 ""
  ${KIT_SELF} build --image-only ${WORK}/shake.kit -o ${WORK}/shake.kimg)
run_expect("alternate debug entry" 0 "7\n"
  ${KIT_SELF} run ${WORK}/shake.kimg --entry unusedTreeShakeProbe 2)

run_expect("build demo_self" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/tests/data/projects/app -o ${WORK}/demo_self)
run_expect("run demo_self" 0 "# hits 2\n# misses 1\n0\n"
  ${WORK}/demo_self)

run_expect("build metrics.klib" 0 ""
  ${KIT_SELF} build ${SRC_DIR}/tests/data/projects/metrics-core -o ${WORK}/metrics.klib)
if(NOT EXISTS ${WORK}/metrics.klib)
  message(FATAL_ERROR "metrics.klib was not created")
endif()

run_expect("build --image-only primes.kimg" 0 ""
  ${KIT_SELF} build --image-only ${SRC_DIR}/examples/primes.kit -o ${WORK}/primes.kimg)
run_expect("run primes.kimg 10000" 0 "1229\n"
  ${KIT_SELF} run ${WORK}/primes.kimg 10000)

# 5. ir inspect
run_match("ir inspect primes.kimg" 0 "fun main"
  ${KIT_SELF} ir inspect -c ${WORK}/primes.kimg main)
run_match("ir inspect -s primes.kimg" 0 "header: version"
  ${KIT_SELF} ir inspect -s ${WORK}/primes.kimg)

# 5b. shell completion: scripts for the three shells and the hidden `__complete` endpoint
run_match("completions bash" 0 "complete -F _kit kit\n$" ${KIT_SELF} completions bash)
run_match("completions zsh" 0 "^#compdef kit\n" ${KIT_SELF} completions zsh)
run_match("completions fish" 0 "complete -c kit -n '__kit_pos \"\" 0' -a 'run'" ${KIT_SELF} completions fish)
run_match("completions nope" 2 "^$" ${KIT_SELF} completions nope)
run_match("completions help" 0 "source <\\(kit completions bash\\)" ${KIT_SELF} completions --help)
run_match("__complete option" 0 "^--entry\t" ${KIT_SELF} __complete -- kit run --en)
run_match("__complete choices" 0 "^--log=gc\n--log=jit\n--log=all\n$" ${KIT_SELF} __complete -- kit run --log=)
run_match("__complete subcommands" 0 "^run\t[^\n]*\n$" ${KIT_SELF} __complete -- kit ru)
execute_process(COMMAND ${KIT_SELF} --help OUTPUT_VARIABLE help_out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0 OR NOT help_out MATCHES "completions" OR help_out MATCHES "__complete")
  message(FATAL_ERROR "kit --help must list completions and hide __complete:\n${help_out}")
endif()
foreach(shell bash zsh fish)
  execute_process(COMMAND ${KIT_SELF} completions ${shell}
                  OUTPUT_FILE ${WORK}/completions.${shell} RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "completions ${shell} failed (${rc})")
  endif()
endforeach()
find_program(BASH_PROGRAM bash)
if(BASH_PROGRAM)
  run_expect("bash -n completions.bash" 0 "" ${BASH_PROGRAM} -n ${WORK}/completions.bash)
endif()
find_program(ZSH_PROGRAM zsh)
if(ZSH_PROGRAM)
  run_expect("zsh -n completions.zsh" 0 "" ${ZSH_PROGRAM} -n ${WORK}/completions.zsh)
endif()

# 6. compile
run_match("compile --help" 0 "usage: kitc"
  ${KIT_SELF} compile --help)
run_expect("compile gcd.kit" 0 ""
  ${KIT_SELF} compile ${STD_ARGS} ${SRC_DIR}/tests/data/programs/gcd.kit --emit-kimg ${WORK}/gcd_c.kimg)
run_match("check gcd_c.kimg" 0 ": ok\n$"
  ${KIT_SELF} check ${WORK}/gcd_c.kimg)

# 7. stack traces name a project's files from their module's directory, wherever the project lies
file(WRITE ${WORK}/trace/lib/kit.toml "[module]\nname = \"lib\"\nkind = \"library\"\n")
file(WRITE ${WORK}/trace/lib/src/Shape.kit
  "package shapes\nfun boom(): Int = 1 / 0\ntrait Shape {\n  val area: Int = boom() + 0\n}\n")
file(WRITE ${WORK}/trace/app/kit.toml
  "[module]\nname = \"trace-app\"\nkind = \"app\"\n\n[dependencies]\nlib = { path = \"../lib\" }\n")
file(WRITE ${WORK}/trace/app/src/Main.kit
  "import shapes.*\nclass Square : Shape\nfun main() {\n  println(Square().area)\n}\n")
set(TRACE "  at [lib]shapes.boom (src/Shape.kit:2:21)
  at [lib]shapes.Shape::$fields (src/Shape.kit:4:19)
  at [trace-app]Square::init (src/Main.kit:2:7)
  at [trace-app]main (src/Main.kit:4:11)
")
execute_process(COMMAND ${KIT_SELF} run ${WORK}/trace/app
                OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
string(FIND "${err}" "division by zero\n${TRACE}" at)
if(NOT rc EQUAL 1 OR at EQUAL -1)
  message(FATAL_ERROR "project stack trace (rc=${rc}):\n${out}\n${err}")
endif()
