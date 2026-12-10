#pragma once

// Name resolution and type checking for .k programs.
//
// The checker walks the AST produced by the parser and annotates it in
// place (Expr::type, NameExpr::sym, CallExpr::fn, MemberCallExpr::builtin,
// ...). Symbols live in the Program so the annotated AST can point at them.
// Lowering (lower.h) runs only on a Program that checked without errors.

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "front/ast.h"
#include "front/diag.h"
#include "front/types.h"

namespace kit::front {

// A local variable, parameter or loop variable.
struct VarSym {
  std::string name;
  const Type* type = nullptr;
  bool is_val = true;
  SourceLoc loc;
};

// A top-level function, a method, or a class constructor.
//
// IR names: a top-level function keeps its name; a method `m` of class `C`
// becomes `C.m` and takes `this` as its first parameter; the constructor of
// `C` is `C.init` (it allocates the object, runs the initializers and
// returns it). Source identifiers cannot contain '.', so these never clash
// with top-level functions.
struct FunSym {
  enum class State { Pending, InProgress, Done };

  std::string name;     // source name (the class name for a constructor)
  std::string ir_name;  // name of the IR function
  std::vector<VarSym*> params;  // declared parameters (without `this`)
  // Declared return type, or the inferred one for `fun f() = expr` (nullptr
  // until the body has been checked).
  const Type* ret = nullptr;
  FunDecl* decl = nullptr;      // null for constructors
  ClassSym* owner = nullptr;    // methods and constructors
  bool is_ctor = false;
  bool is_init_body = false;  // synthetic `C.__init_body(this, params)` for inheritable classes
  bool is_external = false;
  bool is_private = false;
  bool is_open = false;
  bool is_abstract = false;
  bool is_override = false;
  bool is_final = false;
  uint32_t file_id = 0;
  VarSym* this_var = nullptr;   // methods and constructors
  State state = State::Pending;
  std::unordered_map<std::string, const Type*> type_env;  // bound type params for generic instantiations

  bool is_virtual() const { return is_open || is_abstract || is_override; }
};

// A class property: a `val`/`var` constructor parameter or a body property.
// Each one is an IR field; `index` is its position in the IR class.
struct PropSym {
  std::string name;
  const Type* type = nullptr;  // nullptr until inferred from the initializer
  bool is_val = true;
  bool is_private = false;
  SourceLoc loc;
  ClassSym* owner = nullptr;
  uint32_t index = 0;
  PropertyDecl* decl = nullptr;  // null for constructor parameters
};

// A top-level `val`/`var` (module static), or a synthetic enum singleton / entries array.
struct GlobalSym {
  enum class State { Pending, InProgress, Done };

  std::string name;
  const Type* type = nullptr;
  bool is_val = true;
  bool is_private = false;
  SourceLoc loc;
  uint32_t index = 0;
  GlobalDecl* decl = nullptr;            // null for synthetic enum globals
  ClassSym* enum_owner = nullptr;        // non-null for enum entry or `entries`
  uint32_t enum_ordinal = 0;             // entry index into enum_owner->decl->enum_entries
  bool is_enum_entries_array = false;    // true for `Enum.entries`
  State state = State::Pending;
};

struct VSlotSym {
  std::string name;
  FunSym* decl = nullptr;  // declaring method (for signature)
  FunSym* impl = nullptr;  // implementing method on this class (may be abstract on abstract class)
};

struct ClassSym {
  std::string name;          // IR class name (mangled for generic instantiations)
  std::string display_name;  // human-readable name (e.g. "ArrayList<Int>"), or empty if same as `name`
  ClassDecl* decl = nullptr;
  const ClassDecl* generic_template = nullptr;  // original generic template, if instantiated
  std::vector<const Type*> type_args;           // concrete type arguments, if instantiated
  std::unordered_map<std::string, const Type*> type_env;
  std::unordered_map<std::string, const FunDecl*> generic_methods;  // non-virtual generic methods
  bool is_private = false;
  bool is_interface = false;
  bool is_open = false;
  bool is_abstract = false;
  bool is_sealed = false;
  bool is_enum = false;
  bool supertypes_resolved = false;
  bool hierarchy_resolved = false;
  uint32_t file_id = 0;
  const Type* type = nullptr;                  // the non-null class/interface type
  ClassSym* parent = nullptr;                  // superclass, or nullptr
  std::vector<ExprPtr>* super_args = nullptr;  // points into decl->supertypes[k].ctor_args
  std::vector<ClassSym*> interfaces;           // directly implemented/extended interfaces
  std::vector<ClassSym*> all_interfaces;       // all transitively implemented/extended interfaces
  std::vector<ClassSym*> sealed_subclasses;    // direct subclasses/subinterfaces of a sealed type
  std::vector<PropSym*> props;                 // own properties in field order
  std::unordered_map<std::string, PropSym*> props_by_name;
  std::unordered_map<std::string, FunSym*> methods;
  std::vector<VSlotSym> vtable;                // classes: full vtable (parent prefix + own); interfaces: own slots
  std::unordered_map<std::string, uint32_t> vtable_by_name;
  FunSym* ctor = nullptr;
  FunSym* init_body = nullptr;                 // `C.__init_body` for inheritable classes
  std::vector<GlobalSym*> enum_entries;
  std::unordered_map<std::string, GlobalSym*> enum_entries_by_name;
  GlobalSym* entries_global = nullptr;

  bool is_inheritable() const { return is_open || is_abstract || is_sealed; }
  bool is_instantiable() const { return !is_interface && !is_abstract && !is_sealed && !is_enum; }
  const std::string& pretty_name() const { return display_name.empty() ? name : display_name; }
};

// One compilation unit and everything the passes attach to it.
struct Program {
  TypeContext types;
  std::unique_ptr<File> file;
  std::vector<std::unique_ptr<ClassDecl>> instantiated_classes;  // cloned ASTs for generic specializations
  std::vector<std::unique_ptr<FunDecl>> instantiated_funs;       // cloned ASTs for generic specializations
  uint32_t num_stdlib_files = 0;  // file IDs [0, num_stdlib_files) are bundled std/*.k
  std::deque<VarSym> vars;
  std::deque<PropSym> props;
  std::deque<GlobalSym> globals;  // in declaration order across files
  std::deque<ClassSym> classes;   // in declaration order
  std::deque<FunSym> funs;        // in declaration order (a class's constructor and methods at the class)
  ClassSym* string_class = nullptr;
  FunSym* string_equals_fn = nullptr;
  FunSym* string_plus_fn = nullptr;

  bool is_stdlib(uint32_t file_id) const { return file_id < num_stdlib_files; }
};

// Resolves names and checks types; reports errors to `diags`.
// Returns true if the program is well-typed.
bool check_program(Program& program, Diagnostics& diags);

// Where an expression starts in the source (the leftmost token).
SourceLoc start_of(const Expr& e);

}  // namespace kit::front
