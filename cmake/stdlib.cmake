# Use the same source order and resource paths for kit, bootstrap and CLI tests.
# std/kit is the runtime library; std/test is the test-only assertion module.
file(GLOB_RECURSE STD_FILES "${SRC_DIR}/std/kit/*.kit")
file(GLOB_RECURSE STD_TEST_FILES "${SRC_DIR}/std/test/*.kit")
set(STD_ARGS)
set(RES_ARGS)
foreach(f IN LISTS STD_FILES)
  list(APPEND STD_ARGS --std "${f}")
endforeach()
foreach(f IN LISTS STD_FILES STD_TEST_FILES)
  file(RELATIVE_PATH name "${SRC_DIR}" "${f}")
  list(APPEND RES_ARGS --resource "${name}=${f}")
endforeach()
