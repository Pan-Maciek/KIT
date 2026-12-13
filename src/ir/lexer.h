#pragma once

#include <string_view>

namespace kit {

// Whether `s` is exactly one IR identifier: `[module]a.b.Name::member`, where
// the `[module]` prefix and the `::` parts are optional.
bool is_ir_identifier(std::string_view s);

}  // namespace kit
