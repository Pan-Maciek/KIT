#pragma once

// Linking a Module: resolving its symbolic references to indices and deriving
// dispatch slots and box links. The runtime runs it on every loaded image
// (src/image/image.cpp); combining module parts is compiler/image/ImageLinker.kit.
//
// This header depends on the representation (ir/ir.h), never the other way round.

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

// Links `m` completely: the steps below, plus CallInfo::callee_index / slot_index and the MemberRef, GlobalRef,
// interface and initializer indices, all by name. Returns an error message for the first unknown callee /
// class / field / global.
std::expected<void, std::string> link_module(Module& m);

// Resolves each box's field (ClassInfo::box_field_index) and links each boxed struct to its box
// (StructInfo::box_class). An error for an unknown field or struct, or a struct with two boxes.
std::expected<void, std::string> link_boxes(Module& m);

// Resolves the implementations named by interface declarations and entries (the interfaces must be resolved) and
// derives every interface's ClassInfo::vtable and every IfaceImplInfo::impls. Slots are numbered here, at final link:
// an interface's table is its declarations in (name, signature) order; a class has no table of its own. `at_class`
// receives the class an error is about.
std::expected<void, std::string> link_dispatch(Module& m, uint32_t* at_class = nullptr);

// Colors the interface slots (VMethodInfo::color, Module::num_dispatch_colors) as part of link_dispatch, and sets
// CallInfo::color of every call from the slot it names (link_module does so after resolving the calls; a caller that
// resolves them itself calls this).
void assign_call_colors(Module& m);

}  // namespace kit
