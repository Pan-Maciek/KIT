#pragma once

// Linking a Module: resolving its symbolic references to indices and deriving
// dispatch slots and box links. The runtime runs it on every loaded image
// (src/image/image.cpp); combining module parts is compiler/image/Linker.k.
//
// This header depends on the representation (ir/ir.h), never the other way round.

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "ir/ir.h"

namespace kit {

// Links `m` completely: the steps below, plus CallInfo::callee_index / slot_index and the MemberRef, GlobalRef,
// parent, interface and initializer indices, all by name. Returns an error message for the first unknown callee /
// class / field / global.
std::expected<void, std::string> link_module(Module& m);

// The single steps, for a caller that resolves the rest itself and wants its own error locations (the test-only KIR
// parser, tests/kir_legacy).

// Resolves each box's field (ClassInfo::box_field_index) and links each boxed struct to its box
// (StructInfo::box_class). An error for an unknown field or struct, or a struct with two boxes.
std::expected<void, std::string> link_boxes(Module& m);

// Resolves the implementations named by virtual declarations, overrides and interface entries (the parents and
// interfaces must be resolved) and derives every ClassInfo::vtable and IfaceImplInfo::impls. Slots are numbered
// here, at final link: a class's table is its parent's, with overrides applied, followed by its own new declarations
// in (name, signature) order; an interface's table is its declarations in that order. `at_class` receives the class
// an error is about. Canonicalizes declaration signatures first.
std::expected<void, std::string> link_dispatch(Module& m, uint32_t* at_class = nullptr);

// Colors the interface slots (VMethodInfo::color, Module::num_dispatch_colors) as part of link_dispatch, and sets
// CallInfo::color of every call from the slot it names (link_module does so after resolving the calls; a caller that
// resolves them itself calls this).
void assign_call_colors(Module& m);

// A signature may write a type parameter by name (`[ref<Box<#T>>, #T]`) instead of by ordinal (`#0`): the name is
// one of the type parameters of the declaration the signature identifies (a function's, or the declaring class's
// for a virtual method). These rewrite such names to the canonical `#i` form that the rest of the IR compares, and
// leave a signature alone when no declaration matches (the later lookup then reports it as unknown).
// The first covers function references (`= impl`, global and struct hooks), `override`/`implement` signatures and
// direct calls; the second covers virtual and interface calls and needs the derived vtables (link_dispatch).
void canonicalize_decl_sigs(Module& m);
void canonicalize_call_sigs(Module& m);

// `sig` (canonical) with `#i` written as the names of `scope`, the inverse of the above, for printing.
std::string name_sig_params(std::string_view sig, std::span<const TypeParam> scope);

}  // namespace kit
