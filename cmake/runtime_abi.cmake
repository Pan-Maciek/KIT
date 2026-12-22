# Writes OUT, which defines kit::runtime_abi(): a hash of the runtime's sources (SRC_DIR, without the parts that
# compiled code cannot see) and of how they are built (CONFIG). Compiled code in an image is used only by the runtime
# with the same one (src/runtime/saved.h).
file(GLOB_RECURSE files RELATIVE ${SRC_DIR} "${SRC_DIR}/*.h" "${SRC_DIR}/*.cpp" "${SRC_DIR}/*.def" "${SRC_DIR}/*.c" "${SRC_DIR}/*.S")
list(SORT files)
set(all "${CONFIG}")
foreach(f IN LISTS files)
  file(SHA256 "${SRC_DIR}/${f}" h)
  string(APPEND all "\n${f} ${h}")
endforeach()
string(SHA256 h "${all}")
string(SUBSTRING ${h} 0 16 h)
file(WRITE "${OUT}" "#include \"runtime/saved.h\"\n\nuint64_t kit::runtime_abi() { return 0x${h}; }\n")
