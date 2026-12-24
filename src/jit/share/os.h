#pragma once

// What the JIT needs of the operating system (jit/os/).

#include <cstddef>
#include <string_view>

namespace kit::jit_os {

// Reserves `bytes` of zeroed, writable memory, committed as it is touched. Null on failure.
void* reserve_table(std::size_t bytes);
void release_table(void* ptr, std::size_t bytes);
// Turns whole pages of data, once written, into code. False if the system does not allow it.
bool make_executable(void* ptr, std::size_t bytes);
bool make_writable(void* ptr, std::size_t bytes);
std::size_t page_size();
unsigned long process_id();
// Makes newly written code visible to instruction fetch.
void flush_icache(void* base, std::size_t size);
std::string_view os_name();

}  // namespace kit::jit_os
