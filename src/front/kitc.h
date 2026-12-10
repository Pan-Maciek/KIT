#pragma once

// Alternative .k front end backed by the self-hosted compiler (compiler/*.k).
// See kitc.cpp. front::compile() uses it whenever KIT_KITC is set.

#include <span>

#include "front/compile.h"
#include "ir/ir.h"

namespace kit::front {

// The kitc module named by the KIT_KITC environment variable, loaded on first
// use; nullptr if KIT_KITC is unset or empty. Exits the process if it cannot
// be loaded.
const Module* kitc_module();

// Compiles `files` (plus the bundled std/*.k) by running `kitc` in the interpreter.
CompileResult compile_with_kitc(const Module& kitc, std::span<const SourceFile> files);

}  // namespace kit::front
