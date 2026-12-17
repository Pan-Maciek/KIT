#pragma once

#include <string>
#include <string_view>

namespace kit {

// Returns a decimal exit status, or a diagnostic on link/spawn failure.
std::string run_linked_compiler(std::string_view source, std::string_view archives,
                                std::string_view program, std::string_view request);

}  // namespace kit
