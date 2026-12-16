#include "ir/parser.h"

#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ir/lexer.h"
#include "ir/link.h"
#include "ir/string_literal.h"

namespace kit {

namespace {

// Grammar (see docs/internals/ir.md):
//
//   module    := NL* ((struct | class | function) NL*)* EOF
//   struct    := 'struct' IDENT 'size' NUMBER 'align' NUMBER NL ('field' IDENT ':' type 'at' NUMBER NL)* 'end'
//   class     := ['abstract'] 'class' IDENT [tparams] NL members 'end'
//              | 'interface' IDENT [tparams] ['extends' IDENT [targs] (',' IDENT [targs])*] NL members 'end'
//   function  := ['extern'] 'fun' IDENT [tparams] '(' [param (',' param)*] ')' [':' type] NL
//                ('regs' param (',' param)* NL)*
//                block+
//                'end' (NL | EOF)
//   param     := REG ':' type
//   tparams   := '<' ['this'] IDENT [':' type] (',' ['this'] IDENT [':' type])* '>'
//   type      := prim | TPARAM ['?'] | 'ref' '?' | 'ref' '<' elem '>' | 'struct' '<' IDENT '>' | 'byref' '<' elem '>'
//   elem      := (prim | TPARAM | IDENT [targs]) ('?' | '[' ']')*
//   targs     := '<' elem (',' elem)* '>'
//   block     := IDENT ':' NL (instr NL)*
//   instr     := [REG '='] OPCODE operands ['!' 'site' NUMBER]

struct ParseFail {
  Token at;
  std::string message;
};

class Parser {
 public:
  explicit Parser(std::string_view src) : toks_(tokenize(src)) {}

  // `Owner::member`: splits at the last `::`. Empty parts on failure.
  static std::pair<std::string_view, std::string_view> split_member(std::string_view text) {
    std::size_t sep = text.rfind("::");
    if (sep == std::string_view::npos || sep == 0 || sep + 2 == text.size()) return {};
    return {text.substr(0, sep), text.substr(sep + 2)};
  }

  // After `Owner<args>`: `::` before a member name.
  void expect_member_sep(std::string_view what) {
    expect(Tok::Colon, std::format("'::' and a {}", what));
    expect(Tok::Colon, "'::'");
  }

  Module parse_module(bool resolve) {
    Module m;
    std::unordered_map<std::string, Token> fn_names;
    std::unordered_map<std::string, Token> class_names;
    std::unordered_map<std::string, Token> global_names;
    skip_newlines();
    while (!at(Tok::Eof)) {
      if (at_ident("module")) {
        parse_module_def(m);
        skip_newlines();
        continue;
      }
      if (at_ident("meta")) {
        parse_meta();
        skip_newlines();
        continue;
      }
      if (at_ident("native") || at_ident("intrinsic") || at_ident("c")) {
        kind_ = at_ident("native") ? BindingKind::Native : at_ident("c") ? BindingKind::C : BindingKind::Intrinsic;
        next();
        Token binding = expect(Tok::Ident, "native binding");
        if (native_) fail(binding, "duplicate 'native' line");
        native_ = binding;
        expect_eol();
        skip_newlines();
        continue;
      }
      if (native_ && !at_ident("extern")) fail(*native_, "'native' must precede an extern function");
      if (at_ident("entry") && meta_) fail(tok(), "'meta' must precede a declaration");
      if (at_ident("entry")) {
        next();
        Token e = expect(Tok::Ident, "entry function name");
        if (!m.entry.empty()) fail(e, "duplicate entry declaration");
        m.entry = parse_fn_ref(e);
        entry_tok_ = e;
        expect_eol();
        skip_newlines();
        continue;
      }
      if (at_ident("global")) {
        Token name_tok;
        DeclMeta meta = take_meta();
        GlobalInfo g = parse_global(name_tok);
        g.meta = std::move(meta);
        if (global_names.contains(g.name)) fail(name_tok, std::format("duplicate global '{}'", g.name));
        global_names.emplace(g.name, name_tok);
        m.globals.push_back(std::move(g));
        skip_newlines();
        continue;
      }
      if (at_ident("struct")) {
        Token name_tok;
        DeclMeta meta = take_meta();
        StructInfo st = parse_struct(name_tok);
        st.meta = std::move(meta);
        if (struct_names_.contains(st.name)) fail(name_tok, std::format("duplicate struct '{}'", st.name));
        struct_names_.emplace(st.name, name_tok);
        m.structs.push_back(std::move(st));
        skip_newlines();
        continue;
      }
      if (at_ident("class") || at_ident("abstract") || at_ident("interface")) {
        Token name_tok;
        DeclMeta meta = take_meta();
        ClassInfo cls = parse_class(name_tok, static_cast<uint32_t>(m.classes.size()));
        cls.meta = std::move(meta);
        if (class_names.contains(cls.name)) fail(name_tok, std::format("duplicate class '{}'", cls.name));
        class_names.emplace(cls.name, name_tok);
        class_toks_.push_back(name_tok);
        m.classes.push_back(std::move(cls));
        skip_newlines();
        continue;
      }
      Token name_tok;
      DeclMeta meta = take_meta();
      std::optional<Token> native = std::exchange(native_, std::nullopt);
      Function fn = parse_function(name_tok, static_cast<uint32_t>(m.functions.size()));
      fn.meta = std::move(meta);
      if (native) {
        fn.binding_name = std::string(native->text);
        fn.binding_kind = kind_;
      }
      if (fn_names.contains(fn.name + fn.sig()))
        fail(name_tok, std::format("duplicate function '{}' with signature {}", fn.name, fn.sig()));
      fn_names.emplace(fn.name + fn.sig(), name_tok);
      m.functions.push_back(std::move(fn));
      skip_newlines();
    }
    if (meta_) fail(tok(), "'meta' must precede a declaration");
    if (native_) fail(*native_, "'native' must precede an extern function");
    if (!resolve) return m;  // a module part: names are resolved by link_modules()
    // Resolve class hierarchy, vtables, and interface impls.
    for (const PendingClassRef& pr : pending_class_refs_) {
      ClassInfo& c = m.classes[pr.cls];
      if (pr.kind == PendingClassRef::SuperIface) {
        c.super_interface_indices[pr.idx] = m.class_index(c.super_interfaces[pr.idx]);
        if (c.super_interface_indices[pr.idx] == kUnresolved)
          fail(pr.at, std::format("unknown super-interface '{}'", c.super_interfaces[pr.idx]));
      } else if (pr.kind == PendingClassRef::IfaceName) {
        IfaceImplInfo& ii = c.iface_impls[pr.idx];
        ii.iface_index = m.class_index(ii.iface);
        if (ii.iface_index == kUnresolved) fail(pr.at, std::format("unknown interface '{}'", ii.iface));
      }
    }
    {
      // Number the virtual methods and bind the implementations, as the final link does.
      uint32_t bad = 0;
      if (auto r = link_boxes(m); !r) fail(tok(), r.error());
      if (auto r = link_dispatch(m, &bad); !r) fail(bad < class_toks_.size() ? class_toks_[bad] : tok(), r.error());
    }
    for (StructInfo& st : m.structs) {
      auto resolve_fn = [&](const std::string& name, uint32_t& index) {
        if (name.empty()) return;
        index = m.index_of(name);
        if (index == kUnresolved)
          fail(struct_names_.at(st.name), std::format("struct references unknown function '{}'", name));
      };
      resolve_fn(st.equals_fn, st.equals_index);
      resolve_fn(st.hash_fn, st.hash_index);
    }
    canonicalize_call_sigs(m);
    // Resolve calls now that every function and class is known.
    for (const PendingCall& pc : pending_calls_) {
      CallInfo& ci = m.functions[pc.fn].calls[pc.call];
      if (ci.method.empty()) {
        ci.callee_index = m.index_of(ci.callee + ci.sig);
        if (ci.callee_index == kUnresolved)
          fail(pc.at, std::format("call to {} function '{}{}'",
                                  m.has_function_named(ci.callee) ? "unknown or ambiguous" : "unknown", ci.callee, ci.sig));
      } else {
        ci.callee_index = m.class_index(ci.callee);
        if (ci.callee_index == kUnresolved)
          fail(pc.at, std::format("virtual call on unknown type '{}'", ci.callee));
        ci.slot_index = m.classes[ci.callee_index].vmethod_index(ci.method, ci.sig);
        if (ci.slot_index == kUnresolved)
          fail(pc.at, std::format("type '{}' has no (unambiguous) virtual method '{}{}'", ci.callee, ci.method, ci.sig));
      }
    }
    assign_call_colors(m);
    // Classes named in types (ref<Foo>, ref<Array<Foo>>) must exist.
    for (const Token& t : class_uses_)
      if (m.class_index(t.text) == kUnresolved) fail(t, std::format("unknown class '{}'", t.text));
    for (const Token& t : struct_uses_)
      if (m.struct_index(t.text) == kUnresolved) fail(t, std::format("unknown struct '{}'", t.text));
    // Resolve `new Foo` / `Foo.x` operands.
    for (const PendingMember& pm : pending_members_) {
      MemberRef& mr = m.functions[pm.fn].members[pm.member];
      mr.class_index = m.class_index(mr.cls);
      if (mr.class_index == kUnresolved) {
        mr.struct_index = m.struct_index(mr.cls);
        if (mr.struct_index == kUnresolved) fail(pm.at, std::format("unknown class '{}'", mr.cls));
      }
      if (mr.field.empty()) continue;
      const bool is_struct = mr.struct_index != kUnresolved;
      mr.field_index = is_struct ? m.structs[mr.struct_index].field_index(mr.field)
                                 : m.classes[mr.class_index].field_index(mr.field);
      if (mr.field_index == kUnresolved)
        fail(pm.at, std::format("{} '{}' has no field '{}'", is_struct ? "struct" : "class", mr.cls, mr.field));
    }
    // Resolve global.load / global.store operands.
    for (const PendingGlobal& pg : pending_globals_) {
      GlobalRef& gr = m.functions[pg.fn].globals[pg.global];
      gr.global_index = m.global_index(gr.name);
      if (gr.global_index == kUnresolved) fail(pg.at, std::format("unknown global '{}'", gr.name));
    }
    {
      std::size_t k = 0;
      for (GlobalInfo& g : m.globals) {
        if (g.init.empty()) continue;
        g.init_index = m.index_of(g.init);
        if (g.init_index == kUnresolved) fail(pending_global_inits_[k], std::format("unknown initializer function '{}'", g.init));
        ++k;
      }
    }
    for (const auto& [ci, at] : pending_immortal_inits_) {
      ClassInfo& c = m.classes[ci];
      c.immortal_init_index = m.index_of(c.immortal_init);
      if (c.immortal_init_index == kUnresolved)
        fail(at, std::format("unknown initializer function '{}'", c.immortal_init));
    }
    if (!m.entry.empty() && !m.find(m.entry))
      fail(entry_tok_, std::format("unknown entry function '{}'", m.entry));
    return m;
  }

 private:
  struct PendingCall {
    uint32_t fn;
    uint32_t call;
    Token at;
  };
  struct PendingLabel {
    std::size_t block, instr;
    uint16_t Instr::*field;
    Token at;
  };
  struct PendingEdge {
    uint32_t call;
    BlockId CallInfo::*field;
    Token at;
  };
  struct PendingHandler {
    std::size_t handler;
    Token first, last, target;
  };
  struct PendingSwitchLabel {
    uint32_t sw_index;
    std::size_t case_index;  // kDefaultCase for default_block
    Token at;
  };
  static constexpr std::size_t kDefaultCase = std::numeric_limits<std::size_t>::max();

  std::vector<Token> toks_;
  std::size_t pos_ = 0;
  std::vector<PendingCall> pending_calls_;
  struct PendingMember {
    uint32_t fn;
    uint32_t member;
    Token at;
  };
  std::vector<PendingMember> pending_members_;
  struct PendingGlobal {
    uint32_t fn;
    uint32_t global;
    Token at;
  };
  std::vector<PendingGlobal> pending_globals_;
  std::optional<DeclMeta> meta_;  // the 'meta' line before the next declaration
  BindingKind kind_ = BindingKind::Native;
  std::optional<Token> native_;   // the 'native' line before the next extern function
  struct PendingClassRef {
    enum Kind : uint8_t { SuperIface, IfaceName } kind;
    uint32_t cls;
    uint32_t idx;
    uint32_t sub;
    Token at;
  };
  std::vector<PendingClassRef> pending_class_refs_;
  std::vector<Token> class_toks_;  // the name token of each class, for errors of the link
  Token entry_tok_ = {};
  std::vector<Token> pending_global_inits_;  // `init F` names, resolved at the end
  std::vector<std::pair<uint32_t, Token>> pending_immortal_inits_;  // the same for immortal classes
  std::vector<Token> class_uses_;  // class names used inside ref<...>
  std::vector<Token> struct_uses_;  // struct names used inside struct<...>
  std::unordered_map<std::string, Token> struct_names_;
  // Type parameters in scope (the class or function being parsed), or null.
  const std::vector<TypeParam>* tparams_ = nullptr;

  // Per-function state.
  std::unordered_map<std::string_view, Reg> regs_;
  std::unordered_map<std::string_view, BlockId> labels_;
  std::vector<PendingLabel> pending_labels_;
  std::vector<PendingSwitchLabel> pending_switch_labels_;
  std::vector<PendingEdge> pending_edges_;
  std::vector<PendingHandler> pending_handlers_;

  const Token& tok() const { return toks_[pos_]; }
  const Token& peek(std::size_t n = 1) const {
    return toks_[std::min(pos_ + n, toks_.size() - 1)];
  }
  bool at(Tok k) const { return tok().kind == k; }
  bool at_ident(std::string_view s) const { return at(Tok::Ident) && tok().text == s; }
  Token next() {
    Token t = tok();
    if (t.kind == Tok::Error) fail(t, std::string(t.text));
    if (pos_ + 1 < toks_.size()) ++pos_;
    return t;
  }

  [[noreturn]] static void fail(const Token& t, std::string msg) { throw ParseFail{t, std::move(msg)}; }

  static std::string describe(const Token& t) {
    switch (t.kind) {
      case Tok::Newline:
      case Tok::Eof: return std::string(tok_name(t.kind));
      case Tok::Reg: return std::format("'%{}'", t.text);
      case Tok::Error: return std::string(t.text);
      default: return std::format("'{}'", t.text);
    }
  }

  Token expect(Tok k, std::string_view what) {
    if (at(Tok::Error)) next();  // reports the lexer error
    if (!at(k)) fail(tok(), std::format("expected {}, found {}", what, describe(tok())));
    return next();
  }
  void expect_keyword(std::string_view kw) {
    if (!at_ident(kw)) fail(tok(), std::format("expected '{}', found {}", kw, describe(tok())));
    next();
  }
  void expect_eol() {
    if (at(Tok::Eof)) return;
    expect(Tok::Newline, "end of line");
  }
  // `!` before a return type: the function is fallible.
  bool accept_bang() {
    if (!at(Tok::Bang)) return false;
    next();
    return true;
  }
  void skip_newlines() {
    while (at(Tok::Newline)) next();
  }

  // Inside signature brackets a type parameter is spelled `#N` (its ordinal in the declaring scope); outside,
  // by name.
  bool sig_mode_ = false;

  std::optional<Type> param_type(std::string_view name) const {
    if (sig_mode_) {
      if (!name.starts_with('#') || name.size() < 2) return std::nullopt;
      if (name[1] < '0' || name[1] > '9') return Type::param(name.substr(1), kNamedParam);  // `#T`: see kNamedParam
      uint32_t idx = 0;
      auto [end, ec] = std::from_chars(name.data() + 1, name.data() + name.size(), idx);
      if (ec != std::errc() || end != name.data() + name.size()) return std::nullopt;
      return Type::param(name, idx);
    }
    if (!tparams_) return std::nullopt;
    if (!name.starts_with('#')) return std::nullopt;
    std::string_view bare = name.substr(1);
    for (std::size_t i = 0; i < tparams_->size(); ++i)
      if ((*tparams_)[i].name == bare) return Type::param(bare, static_cast<uint32_t>(i));
    return std::nullopt;
  }

  // type := prim | TPARAM ['?'] | 'ref' ['?'] | 'ref' '<' elem '>'
  // Inside ref<...>, `?` makes the type so far nullable: ref<Array<Node?>> is a
  // non-null array of nullable Nodes, ref<Array<i32>?> a nullable array of i32.
  Type parse_type_tok() {
    Token t = expect(Tok::Ident, "type");
    if (t.text == "ref" && at(Tok::Question)) {
      next();
      return Type::ref();
    }
    if ((t.text == "struct" || t.text == "byref") && at(Tok::Less)) return parse_value_type(t);
    if (t.text == "ref" && at(Tok::Less)) {
      next();  // '<'
      Token e = tok();
      bool bare = false;
      Type ty = parse_elem(bare);
      expect(Tok::Greater, "'>'");
      if (bare)
        fail(e, std::format("'ref<{}>' is not a reference type (did you mean '{}'?)", e.text,
                            ty.is_param() ? std::string(e.text) : std::format("ref<Array<{}>>", e.text)));
      return ty;
    }
    if (auto p = param_type(t.text)) {
      Type ty = *p;
      if (at(Tok::Question)) {
        next();
        ty = ty.or_null();
      }
      return ty;
    }
    auto ty = parse_type(t.text);
    if (!ty) fail(t, std::format("unknown type '{}'", t.text));
    if (at(Tok::Question) && !ty->nullable && !ty->is_void()) {
      next();
      return ty->or_null();
    }
    return *ty;
  }

  // elem := (prim | TPARAM | IDENT [targs]) ['?']
  // `bare` is set for a primitive, `ref` or type parameter: no ref<...> of its own.
  Type parse_elem(bool& bare) {
    Token e = expect(Tok::Ident, "type name");
    Type ty;
    bool simple_base = false;
    if ((e.text == "struct" || e.text == "byref") && at(Tok::Less)) {
      ty = parse_value_type(e);
      if (at(Tok::Question)) fail(tok(), std::format("'{}?': only reference types can be nullable", to_string(ty)));
      bare = false;
      return ty;
    } else if (auto prim = parse_type(e.text)) {
      if (prim->is_void()) fail(e, "'void' is not an element type");
      ty = *prim;  // `ref` (untyped) parses as non-null
      simple_base = true;
    } else if (auto p = param_type(e.text)) {
      ty = *p;
      simple_base = true;
    } else if (e.text == "fn") {
      expect(Tok::Less, "'<'");
      expect(Tok::LParen, "'('");
      std::vector<Type> params;
      if (!at(Tok::RParen)) {
        do {
          bool pb = false;
          params.push_back(parse_elem(pb));
        } while (at(Tok::Comma) && (next(), true));
      }
      expect(Tok::RParen, "')'");
      expect(Tok::Arrow, "'->'");
      const bool fallible = accept_bang();
      Type ret = Type::void_();
      if (at_ident("void")) {
        next();
      } else {
        bool rb = false;
        ret = parse_elem(rb);
      }
      expect(Tok::Greater, "'>'");
      ty = Type::ref_func(params, ret, fallible);
    } else if (auto kind = array_kind_named(e.text)) {
      std::vector<Type> args = parse_type_args();
      if (args.size() != 1) fail(e, std::format("'{}' takes one type argument", e.text));
      ty = Type::ref_array(args[0], *kind);
    } else {
      std::vector<Type> args;
      if (at(Tok::Less)) args = parse_type_args();
      if (e.text != "String" || !args.empty()) class_uses_.push_back(e);
      ty = Type::ref_class(e.text, args);
    }
    while (at(Tok::Question)) {
      Token q = next();
      if (ty.is_struct() || ty.is_byref())
        fail(q, std::format("'{}?': structs and byrefs cannot be nullable yet", to_string(ty)));
      if (ty.nullable) fail(q, "duplicate '?'");
      ty = ty.or_null();
    }
    bare = simple_base;
    return ty;
  }

  // 'struct' '<' IDENT '>' or 'byref' '<' elem '>', after the keyword `t`.
  Type parse_value_type(const Token& t) {
    expect(Tok::Less, "'<'");
    Type ty;
    if (t.text == "struct") {
      Token name = expect(Tok::Ident, "struct name");
      if (is_reserved_type_name(name.text)) fail(name, std::format("'{}' is a reserved type name", name.text));
      struct_uses_.push_back(name);
      ty = Type::struct_(name.text);
    } else {
      bool bare = false;
      ty = Type::byref(parse_elem(bare));
    }
    expect(Tok::Greater, "'>'");
    return ty;
  }

  // targs := '<' elem (',' elem)* '>'
  std::vector<Type> parse_type_args() {
    expect(Tok::Less, "'<'");
    std::vector<Type> args;
    do {
      bool bare = false;
      args.push_back(parse_elem(bare));
    } while (at(Tok::Comma) && (next(), true));
    expect(Tok::Greater, "'>'");
    return args;
  }

  // tparams := '<' ['this'] IDENT [':' type] (',' ...)* '>'. `num_this` is
  // null for classes (no `this` parameters).
  void parse_type_params(std::vector<TypeParam>& out, uint16_t* num_this) {
    expect(Tok::Less, "'<'");
    tparams_ = &out;
    do {
      bool is_this = false;
      if (num_this && at_ident("this") && peek().kind == Tok::Ident) {
        next();
        is_this = true;
      }
      Token n = expect(Tok::Ident, "type parameter name");
      if (n.text.size() > 1 && n.text[0] == '#' && n.text[1] >= '0' && n.text[1] <= '9')
        fail(n, "a type parameter is named '#Name', not '#N'");
      if (is_this && out.size() != *num_this) fail(n, "'this' type parameters must come first");
      if (!n.text.starts_with('#')) fail(n, "a type parameter is named '#Name'");
      std::string_view bare = n.text.substr(1);
      if (is_reserved_type_name(bare) || bare == "String")
        fail(n, std::format("'{}' is a reserved type name", bare));
      if (bare.find('.') != std::string_view::npos) fail(n, "type parameter names cannot contain '.'");
      for (const TypeParam& tp : out)
        if (tp.name == bare) fail(n, std::format("duplicate type parameter '{}'", n.text));
      out.push_back({std::string(bare), Type::void_()});
      if (is_this) ++*num_this;
      if (at(Tok::Colon)) {
        next();
        Type b = parse_type_tok();
        out.back().bound = b;
      }
    } while (at(Tok::Comma) && (next(), true));
    expect(Tok::Greater, "'>'");
  }

  // '[' [type (',' type)*] ']' after a function reference: its open signature, canonicalized.
  std::string parse_sig_suffix() {
    expect(Tok::LBracket, "'['");
    sig_mode_ = true;
    std::vector<Type> ps;
    if (!at(Tok::RBracket)) {
      do {
        ps.push_back(parse_type_tok());
      } while (at(Tok::Comma) && (next(), true));
    }
    sig_mode_ = false;
    expect(Tok::RBracket, "']'");
    return signature_suffix(ps);
  }

  // A function reference: NAME ['[' signature ']'], as the text `name[sig]` (see Module::index_of).
  std::string parse_fn_ref(const Token& name) {
    std::string ref(name.text);
    if (at(Tok::LBracket)) ref += parse_sig_suffix();
    return ref;
  }

  std::string parse_meta_text() {
    if (at(Tok::Ident)) {
      Token t = next();
      if (t.text == "_") return {};
      fail(t, "expected '_' or a quoted metadata string");
    }
    Token t = expect(Tok::String, "metadata string");
    std::size_t off = 0;
    auto text = decode_string_literal(t.text, &off);
    if (!text) fail(t, text.error());
    return *text;
  }

  std::string parse_quoted(const char* what) {
    Token t = expect(Tok::String, what);
    std::size_t off = 0;
    auto text = decode_string_literal(t.text, &off);
    if (!text) fail(t, text.error());
    return *text;
  }

  void parse_module_def(Module& m) {
    expect_keyword("module");
    Token at_name = peek(0);
    ModuleDef def;
    def.name = parse_quoted("module name");
    def.version = parse_quoted("module version");
    if (at_ident("deps")) {
      next();
      do {
        def.dependencies.push_back(parse_quoted("dependency name"));
      } while (at(Tok::Comma) && (next(), true));
    }
    if (at_ident("implicit")) {
      next();
      def.implicit = true;
    }
    expect_eol();
    for (const ModuleDef& other : m.modules)
      if (other.name == def.name) fail(at_name, std::format("duplicate module '{}'", def.name));
    m.modules.push_back(std::move(def));
  }

  // meta public|internal|private [<generated kind>] [owner "Type"] [file "Name.k"]
  void parse_meta() {
    Token kw = tok();
    expect_keyword("meta");
    if (meta_) fail(kw, "duplicate 'meta' line");
    DeclMeta meta;
    Token visibility = expect(Tok::Ident, "visibility");
    if (visibility.text == "public") meta.visibility = Visibility::Public;
    else if (visibility.text == "internal") meta.visibility = Visibility::Internal;
    else if (visibility.text == "private") meta.visibility = Visibility::Private;
    else fail(visibility, std::format("unknown visibility '{}'", visibility.text));
    if (at(Tok::Ident) && !at_ident("owner") && !at_ident("file")) {
      Token kind = next();
      uint8_t g = 1;
      while (g < kGeneratedKinds && generated_kind_name(static_cast<GeneratedKind>(g)) != kind.text) ++g;
      if (g == kGeneratedKinds) fail(kind, std::format("unknown generated kind '{}'", kind.text));
      meta.generated = static_cast<GeneratedKind>(g);
    }
    if (at_ident("owner")) {
      next();
      meta.owner = parse_quoted("owner name");
    }
    if (at_ident("file")) {
      next();
      meta.provenance = parse_quoted("file name");
    }
    expect_eol();
    meta_ = std::move(meta);
  }

  DeclMeta take_meta() {
    DeclMeta meta = meta_ ? std::move(*meta_) : DeclMeta{};
    meta_.reset();
    return meta;
  }

  GlobalInfo parse_global(Token& name_tok) {
    expect_keyword("global");
    name_tok = expect(Tok::Ident, "global name");
    expect(Tok::Colon, "':'");
    Type ty = parse_type_tok();
    if (ty.is_void()) fail(name_tok, "globals cannot have type void");
    GlobalInfo g{std::string(name_tok.text), ty};
    if (at_ident("init")) {
      next();
      Token f = expect(Tok::Ident, "initializer function name");
      g.init = parse_fn_ref(f);
      pending_global_inits_.push_back(f);
    }
    expect_eol();
    return g;
  }

  uint32_t parse_u32(std::string_view what) {
    Token n = expect(Tok::Number, what);
    uint32_t v = 0;
    auto [end, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), v);
    if (ec != std::errc() || end != n.text.data() + n.text.size())
      fail(n, std::format("invalid {} '{}'", what, n.text));
    return v;
  }

  StructInfo parse_struct(Token& name_tok) {
    expect_keyword("struct");
    StructInfo st;
    name_tok = expect(Tok::Ident, "struct name");
    if (is_reserved_type_name(name_tok.text))
      fail(name_tok, std::format("'{}' is a reserved type name", name_tok.text));
    st.name = std::string(name_tok.text);
    expect_keyword("size");
    st.size = parse_u32("struct size");
    expect_keyword("align");
    st.align = parse_u32("struct alignment");
    expect_eol();
    skip_newlines();
    tparams_ = nullptr;
    while (!at_ident("end")) {
      if (at(Tok::Eof)) fail(tok(), std::format("missing 'end' for struct '{}'", st.name));
      if (at_ident("equals") || at_ident("hash")) {
        std::string& fn = at_ident("equals") ? st.equals_fn : st.hash_fn;
        if (!fn.empty()) fail(tok(), std::format("duplicate line in struct '{}'", st.name));
        next();
        Token ft = expect(Tok::Ident, "function name");
        fn = parse_fn_ref(ft);
        expect_eol();
        skip_newlines();
        continue;
      }
      if (at_ident("meta")) {
        parse_meta();
        skip_newlines();
        continue;
      }
      expect_keyword("field");
      Token f = expect(Tok::Ident, "field name");
      if (f.text.find('.') != std::string_view::npos) fail(f, "field names cannot contain '.'");
      if (st.field_index(f.text) != kUnresolved)
        fail(f, std::format("duplicate field '{}' in struct '{}'", f.text, st.name));
      expect(Tok::Colon, "':'");
      Type ty = parse_type_tok();
      expect_keyword("at");
      st.fields.push_back({std::string(f.text), ty, parse_u32("field offset"), take_meta()});
      expect_eol();
      skip_newlines();
    }
    if (meta_) fail(tok(), "'meta' must precede a field");
    next();  // 'end'
    expect_eol();
    return st;
  }

  ClassInfo parse_class(Token& name_tok, uint32_t cls_index) {
    ClassInfo cls;
    if (at_ident("interface")) {
      next();
      cls.is_interface = true;
    } else {
      if (at_ident("abstract")) {
        next();
        cls.is_abstract = true;
      }
      expect_keyword("class");
    }
    name_tok = expect(Tok::Ident, cls.is_interface ? "interface name" : "class name");
    if (is_reserved_type_name(name_tok.text))
      fail(name_tok, std::format("'{}' is a reserved type name", name_tok.text));
    cls.name = std::string(name_tok.text);
    tparams_ = nullptr;
    if (at(Tok::Less)) parse_type_params(cls.type_params, nullptr);
    tparams_ = &cls.type_params;
    if (at_ident("immortal")) {
      if (cls.is_interface) fail(tok(), "an interface cannot be immortal");
      next();
      Token at_count = tok();
      cls.immortal_count = parse_u32("immortal instance count");
      if (cls.immortal_count == 0 || cls.immortal_count > kMaxImmortal) fail(at_count, "invalid immortal instance count");
      if (at_ident("init")) {
        next();
        Token f = expect(Tok::Ident, "initializer function name");
        cls.immortal_init = parse_fn_ref(f);
        pending_immortal_inits_.push_back({cls_index, f});
      }
    }
    if (at_ident("extends")) {
      if (!cls.is_interface) fail(tok(), "a class has no superclass: only an interface extends interfaces");
      next();
      do {
        Token si = expect(Tok::Ident, "super-interface name");
        uint32_t idx = static_cast<uint32_t>(cls.super_interfaces.size());
        cls.super_interfaces.push_back(std::string(si.text));
        cls.super_interface_args.push_back(at(Tok::Less) ? parse_type_args() : std::vector<Type>{});
        cls.super_interface_indices.push_back(kUnresolved);
        pending_class_refs_.push_back({PendingClassRef::SuperIface, cls_index, idx, 0, si});
      } while (at(Tok::Comma) && (next(), true));
    }
    expect_eol();
    skip_newlines();
    while (!at_ident("end")) {
      if (at(Tok::Eof)) fail(tok(), std::format("missing 'end' for class '{}'", cls.name));
      if (at_ident("meta")) {
        parse_meta();
        skip_newlines();
        continue;
      }
      if (meta_ && !at_ident("field") && !at_ident("virtual"))
        fail(tok(), "'meta' must precede a field or virtual method");
      if (at_ident("field")) {
        next();
        Token f = expect(Tok::Ident, "field name");
        if (f.text.find('.') != std::string_view::npos) fail(f, "field names cannot contain '.'");
        if (cls.field_index(f.text) != kUnresolved)
          fail(f, std::format("duplicate field '{}' in class '{}'", f.text, cls.name));
        expect(Tok::Colon, "':'");
        Type ty = parse_type_tok();
        if (ty.is_void()) fail(f, "fields cannot have type void");
        bool readonly = at_ident("readonly");
        if (readonly) next();
        bool inline_array = at_ident("inline");
        if (inline_array) next();
        FieldInfo field{std::string(f.text), ty, readonly, take_meta()};
        field.inline_array = inline_array;
        cls.fields.push_back(std::move(field));
      } else if (at_ident("box")) {
        Token at_box = tok();
        next();
        if (cls.is_box()) fail(at_box, std::format("class '{}' has two 'box' lines", cls.name));
        Type ty = parse_type_tok();
        if (ty.is_void() || ty.nullable || ty.is_ref() || ty.is_param() || ty.is_byref())
          fail(at_box, "'box' needs a struct or primitive type");
        Token f = expect(Tok::Ident, "field name");
        cls.box_of = ty;
        cls.box_field = std::string(f.text);
      } else if (at_ident("virtual")) {
        if (!cls.is_interface) fail(tok(), "only an interface declares virtual methods");
        next();
        Token m = expect(Tok::Ident, "virtual method name");
        if (m.text.find('.') != std::string_view::npos) fail(m, "virtual method names cannot contain '.'");
        VMethodInfo vm;
        vm.name = std::string(m.text);
        expect(Tok::LParen, "'('");
        if (!at(Tok::RParen)) {
          do {
            vm.params.push_back(parse_type_tok());
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RParen, "')'");
        if (at(Tok::Colon)) {
          next();
          vm.fallible = accept_bang();
          vm.ret = parse_type_tok();
        }
        if (at(Tok::Equals)) {
          next();
          Token impl = expect(Tok::Ident, "function name");
          vm.impl = parse_fn_ref(impl);
        }
        vm.meta = take_meta();
        for (const VMethodInfo& other : cls.vdecls)
          if (other.name == vm.name && other.sig() == vm.sig())
            fail(m, std::format("duplicate virtual method '{}{}' in '{}'", vm.name, vm.sig(), cls.name));
        cls.vdecls.push_back(std::move(vm));
      } else if (at_ident("iface")) {
        next();
        Token iname = expect(Tok::Ident, "interface name");
        IfaceImplInfo ii;
        if (at(Tok::Less)) ii.iface_args = parse_type_args();
        ii.iface = std::string(iname.text);
        for (const IfaceImplInfo& other : cls.iface_impls)
          if (other.iface == ii.iface && other.iface_args == ii.iface_args)
            fail(iname, std::format("class '{}' lists interface '{}' twice", cls.name, ii.iface));
        uint32_t ii_idx = static_cast<uint32_t>(cls.iface_impls.size());
        pending_class_refs_.push_back({PendingClassRef::IfaceName, cls_index, ii_idx, 0, iname});
        cls.iface_impls.push_back(std::move(ii));
      } else if (at_ident("implement")) {
        next();
        Token iname = expect(Tok::Ident, "Interface::method");
        IfaceEntryInfo e;
        std::string iface;
        std::vector<Type> args;
        if (at(Tok::Less)) {  // Iface<args>::method
          iface = std::string(iname.text);
          args = parse_type_args();
          expect_member_sep("method name");
          Token mt = expect(Tok::Ident, "method name");
          if (mt.text.find('.') != std::string_view::npos) fail(mt, "method names cannot contain '.'");
          e.name = std::string(mt.text);
        } else {
          auto [owner, member] = split_member(iname.text);
          if (owner.empty() || member.empty())
            fail(iname, std::format("expected Interface::method, found '{}'", iname.text));
          iface = std::string(owner);
          e.name = std::string(member);
        }
        if (!at(Tok::LBracket)) fail(tok(), "expected '[' and the open signature of the implemented method");
        e.sig = parse_sig_suffix();
        if (at(Tok::Equals)) {
          next();
          Token impl = expect(Tok::Ident, "function name");
          e.impl = parse_fn_ref(impl);
        }
        IfaceImplInfo* table = nullptr;
        for (IfaceImplInfo& ii : cls.iface_impls)
          if (ii.iface == iface && ii.iface_args == args) table = &ii;
        if (!table) fail(iname, std::format("'implement {}' needs a preceding 'iface' line for that interface", iface));
        table->entries.push_back(std::move(e));
      } else {
        fail(tok(), std::format("expected 'field', 'virtual', 'iface', 'implement' or 'end', found {}",
                                describe(tok())));
      }
      expect_eol();
      skip_newlines();
    }
    if (meta_) fail(tok(), "'meta' must precede a field or virtual method");
    next();  // 'end'
    expect_eol();
    tparams_ = nullptr;
    return cls;
  }

  void declare_reg(Function& fn, const Token& name, Type type) {
    if (!type.is_register_type())
      fail(name, std::format("registers cannot have type {}", to_string(type)));
    if (regs_.contains(name.text)) fail(name, std::format("duplicate register '%{}'", name.text));
    if (fn.regs.size() >= kMaxRegs) fail(name, "too many registers");
    regs_.emplace(name.text, static_cast<Reg>(fn.regs.size()));
    fn.regs.push_back({std::string(name.text), type});
  }

  Function parse_function(Token& name_tok, uint32_t fn_index) {
    regs_.clear();
    labels_.clear();
    pending_labels_.clear();
    pending_switch_labels_.clear();
    pending_edges_.clear();
    pending_handlers_.clear();

    Function fn;
    if (at_ident("extern")) {
      next();
      fn.binding_kind = BindingKind::Native;
    }
    expect_keyword("fun");
    name_tok = expect(Tok::Ident, "function name");
    fn.name = std::string(name_tok.text);
    tparams_ = nullptr;
    if (at(Tok::Less)) parse_type_params(fn.type_params, &fn.num_this_tparams);
    tparams_ = &fn.type_params;

    expect(Tok::LParen, "'('");
    if (!at(Tok::RParen)) {
      do {
        Token r = expect(Tok::Reg, "parameter register");
        expect(Tok::Colon, "':'");
        declare_reg(fn, r, parse_type_tok());
        ++fn.num_params;
      } while (at(Tok::Comma) && (next(), true));
    }
    expect(Tok::RParen, "')'");
    if (at(Tok::Colon)) {
      next();
      fn.fallible = accept_bang();
      fn.ret = parse_type_tok();
    }
    if (at_ident("captures")) {
      next();
      do {
        fn.captures.push_back(parse_type_tok());
      } while (at(Tok::Comma) && (next(), true));
    }
    expect_eol();
    if (fn.is_extern()) {
      tparams_ = nullptr;
      return fn;
    }
    skip_newlines();

    while (at_ident("regs")) {
      next();
      do {
        Token r = expect(Tok::Reg, "register");
        expect(Tok::Colon, "':'");
        declare_reg(fn, r, parse_type_tok());
      } while (at(Tok::Comma) && (next(), true));
      expect_eol();
      skip_newlines();
    }

    // Blocks.
    while (!(at_ident("end") && peek().kind != Tok::Colon)) {
      if (at(Tok::Eof)) fail(tok(), std::format("missing 'end' for function '{}'", fn.name));
      if (at_ident("catch") && peek().kind != Tok::Colon) break;
      if (!(at(Tok::Ident) && peek().kind == Tok::Colon)) {
        if (fn.blocks.empty())
          fail(tok(), std::format("expected block label (e.g. 'entry:'), found {}", describe(tok())));
        parse_instr(fn, fn_index);
        continue;
      }
      Token label = next();
      next();  // ':'
      if (labels_.contains(label.text)) fail(label, std::format("duplicate block label '{}'", label.text));
      if (fn.blocks.size() >= kMaxBlocks) fail(label, "too many blocks");
      labels_.emplace(label.text, static_cast<BlockId>(fn.blocks.size()));
      fn.blocks.push_back({std::string(label.text), {}});
      expect_eol();
      skip_newlines();
    }
    while (at_ident("catch")) parse_handler(fn);
    Token end_tok = tok();
    if (!at_ident("end")) fail(end_tok, std::format("expected 'catch' or 'end', found {}", describe(end_tok)));
    next();  // 'end'
    expect_eol();

    tparams_ = nullptr;
    if (fn.blocks.empty()) fail(end_tok, std::format("function '{}' has no blocks", fn.name));
    for (const PendingHandler& ph : pending_handlers_) {
      auto block_of = [&](const Token& at) {
        auto it = labels_.find(at.text);
        if (it == labels_.end()) fail(at, std::format("unknown block label '{}'", at.text));
        return it->second;
      };
      ExceptionHandler& h = fn.handlers[ph.handler];
      h.start_block = block_of(ph.first);
      h.end_block = static_cast<BlockId>(block_of(ph.last) + 1);
      h.handler_block = block_of(ph.target);
    }
    for (const PendingLabel& pl : pending_labels_) {
      auto it = labels_.find(pl.at.text);
      if (it == labels_.end()) fail(pl.at, std::format("unknown block label '{}'", pl.at.text));
      fn.blocks[pl.block].instrs[pl.instr].*pl.field = it->second;
    }
    for (const PendingEdge& pe : pending_edges_) {
      auto it = labels_.find(pe.at.text);
      if (it == labels_.end()) fail(pe.at, std::format("unknown block label '{}'", pe.at.text));
      fn.calls[pe.call].*pe.field = it->second;
    }
    for (const PendingSwitchLabel& pl : pending_switch_labels_) {
      auto it = labels_.find(pl.at.text);
      if (it == labels_.end()) fail(pl.at, std::format("unknown block label '{}'", pl.at.text));
      SwitchInfo& sw = fn.switches[pl.sw_index];
      if (pl.case_index == kDefaultCase) sw.default_block = it->second;
      else sw.cases[pl.case_index].target = it->second;
    }
    return fn;
  }

  // `catch Class [first, last] -> handler(%ex)`: blocks first..last (both included, in text order).
  void parse_handler(Function& fn) {
    next();  // 'catch'
    ExceptionHandler h;
    h.catch_class = std::string(expect(Tok::Ident, "class name").text);
    expect(Tok::LBracket, "'['");
    const Token first = expect(Tok::Ident, "block label");
    expect(Tok::Comma, "','");
    const Token last = expect(Tok::Ident, "block label");
    expect(Tok::RBracket, "']'");
    expect(Tok::Arrow, "'->'");
    const Token target = expect(Tok::Ident, "block label");
    expect(Tok::LParen, "'('");
    h.ex_reg = parse_reg();
    expect(Tok::RParen, "')'");
    expect_eol();
    skip_newlines();
    pending_handlers_.push_back({fn.handlers.size(), first, last, target});
    fn.handlers.push_back(std::move(h));
  }

  Reg parse_reg() {
    Token t = expect(Tok::Reg, "register");
    auto it = regs_.find(t.text);
    if (it == regs_.end()) fail(t, std::format("unknown register '%{}'", t.text));
    return it->second;
  }

  // Parses an immediate of type `t` into its 64-bit encoding.
  int64_t parse_imm(TypeKind t) {
    const Token& tk = tok();
    if (at(Tok::Error)) next();
    switch (t) {
      case TypeKind::Bool:
        if (at_ident("true")) { next(); return 1; }
        if (at_ident("false")) { next(); return 0; }
        fail(tk, std::format("expected 'true' or 'false', found {}", describe(tk)));
      case TypeKind::F64: {
        if (!at(Tok::Number) && !at_ident("inf") && !at_ident("nan"))
          fail(tk, std::format("expected f64 literal, found {}", describe(tk)));
        Token n = next();
        double d = 0;
        auto [p, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), d);
        if (ec != std::errc() || p != n.text.data() + n.text.size())
          fail(n, std::format("invalid f64 literal '{}'", n.text));
        return std::bit_cast<int64_t>(d);
      }
      case TypeKind::U32:
      case TypeKind::U64: {
        if (!at(Tok::Number))
          fail(tk, std::format("expected {} literal, found {}", type_kind_name(t), describe(tk)));
        Token n = next();
        uint64_t v = 0;
        auto [p, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), v);
        if (ec == std::errc::result_out_of_range || (t == TypeKind::U32 && v > std::numeric_limits<uint32_t>::max()))
          fail(n, std::format("integer literal '{}' out of range for {}", n.text, type_kind_name(t)));
        if (ec != std::errc() || p != n.text.data() + n.text.size())
          fail(n, std::format("invalid integer literal '{}'", n.text));
        return static_cast<int64_t>(v);
      }
      case TypeKind::I32:
      case TypeKind::I64: {
        if (!at(Tok::Number))
          fail(tk, std::format("expected {} literal, found {}", type_kind_name(t), describe(tk)));
        Token n = next();
        int64_t v = 0;
        auto [p, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), v);
        if (ec == std::errc::result_out_of_range)
          fail(n, std::format("integer literal '{}' out of range for {}", n.text, type_kind_name(t)));
        if (ec != std::errc() || p != n.text.data() + n.text.size())
          fail(n, std::format("invalid integer literal '{}'", n.text));
        if (t == TypeKind::I32 &&
            (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()))
          fail(n, std::format("integer literal '{}' out of range for i32", n.text));
        return v;
      }
      default:
        fail(tk, std::format("immediates of type {} are not allowed", type_kind_name(t)));
    }
  }

  // Register or immediate for operand b.
  void parse_operand_b(Function& fn, Instr& in, TypeKind t) {
    if (at(Tok::Reg)) {
      in.b = parse_reg();
    } else {
      in.flags |= kImmB;
      int64_t v = parse_imm(t);
      in.imm = uses_const_pool(in) ? fn.add_const(v) : static_cast<int32_t>(v);
    }
  }

  static int32_t intern_string(Function& fn, std::string bytes) {
    for (std::size_t i = 0; i < fn.strings.size(); ++i)
      if (fn.strings[i] == bytes) return static_cast<int32_t>(i);
    fn.strings.push_back(std::move(bytes));
    return static_cast<int32_t>(fn.strings.size() - 1);
  }

  int32_t add_member(Function& fn, uint32_t fn_index, const Token& at, std::string cls, std::string field,
                     std::vector<Type> args = {}) {
    for (std::size_t i = 0; i < fn.members.size(); ++i)
      if (fn.members[i].cls == cls && fn.members[i].field == field && fn.members[i].type_args == args)
        return static_cast<int32_t>(i);
    pending_members_.push_back({fn_index, static_cast<uint32_t>(fn.members.size()), at});
    fn.members.push_back({.cls = std::move(cls), .field = std::move(field), .type_args = std::move(args)});
    return static_cast<int32_t>(fn.members.size() - 1);
  }

  int32_t add_global(Function& fn, uint32_t fn_index, const Token& at, std::string name) {
    for (std::size_t i = 0; i < fn.globals.size(); ++i)
      if (fn.globals[i].name == name) return static_cast<int32_t>(i);
    pending_globals_.push_back({fn_index, static_cast<uint32_t>(fn.globals.size()), at});
    fn.globals.push_back({std::move(name)});
    return static_cast<int32_t>(fn.globals.size() - 1);
  }

  void parse_label_ref(Function& fn, uint16_t Instr::*field) {
    Token t = expect(Tok::Ident, "block label");
    pending_labels_.push_back({fn.blocks.size() - 1, fn.blocks.back().instrs.size(), field, t});
  }

  void parse_instr(Function& fn, uint32_t fn_index) {
    Instr in;
    Token start = tok();
    if (at(Tok::Reg)) {
      in.dst = parse_reg();
      expect(Tok::Equals, "'='");
    }
    Token op_tok = expect(Tok::Ident, "opcode");
    auto decoded = op_from_name(op_tok.text);
    if (!decoded) fail(op_tok, std::format("unknown opcode '{}'", op_tok.text));
    in.op = decoded->op;
    in.mod = static_cast<uint8_t>(decoded->mod);
    const OpInfo& info = op_info(in);

    bool needs_dst = info.shape == Shape::Const || info.shape == Shape::Mov ||
                     info.shape == Shape::Unary || info.shape == Shape::Binary ||
                     info.shape == Shape::ConstStr || info.shape == Shape::New ||
                     info.shape == Shape::FieldLoad || info.shape == Shape::GlobalLoad ||
                     info.shape == Shape::TypeOp || info.shape == Shape::ClosureNew ||
                     info.shape == Shape::ClosureCap;
    bool allows_dst = needs_dst || info.shape == Shape::Call || info.shape == Shape::ClosureCall;
    if (needs_dst && in.dst == kNoReg)
      fail(op_tok, std::format("'{}' needs a destination register ('%r = {} ...')", info.name, info.name));
    if (!allows_dst && in.dst != kNoReg)
      fail(start, std::format("'{}' does not produce a value", info.name));

    // Branch-target fixups record the instruction's position before push.
    switch (info.shape) {
      case Shape::Const:
        if (in.op != Op::ConstNull && in.op != Op::Default && in.op != Op::OptNone) {
          int64_t v = parse_imm(info.result);
          in.imm = uses_const_pool(in) ? fn.add_const(v) : static_cast<int32_t>(v);
        }
        break;
      case Shape::Mov:
      case Shape::Unary:
        in.a = parse_reg();
        break;
      case Shape::Binary:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        parse_operand_b(fn, in, info.b);
        break;
      case Shape::Store:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        parse_operand_b(fn, in, info.b);
        expect(Tok::Comma, "','");
        in.c = parse_reg();
        break;
      case Shape::Call: {
        const bool direct = plain_call(in.op) == Op::Call;
        Token callee = expect(Tok::Ident, direct ? "function name" : "Type.method");
        CallInfo ci;
        if (direct) {
          ci.callee = std::string(callee.text);
          if (at(Tok::Less)) ci.type_args = parse_type_args();
        } else if (at(Tok::Less)) {  // Class<args>.method
          ci.callee = std::string(callee.text);
          ci.type_args = parse_type_args();
          expect_member_sep("method name");
          Token m = expect(Tok::Ident, "method name");
          if (m.text.find('.') != std::string_view::npos) fail(m, "method names cannot contain '.'");
          ci.method = std::string(m.text);
        } else {
          auto [owner, member] = split_member(callee.text);
          if (owner.empty() || member.empty())
            fail(callee, std::format("expected Type::method, found '{}'", callee.text));
          ci.callee = std::string(owner);
          ci.method = std::string(member);
        }
        if (at(Tok::LBracket)) ci.sig = parse_sig_suffix();
        expect(Tok::LParen, "'('");
        if (!at(Tok::RParen)) {
          do {
            ci.args.push_back(parse_reg());
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RParen, "')'");
        in.imm = static_cast<int32_t>(fn.calls.size());
        pending_calls_.push_back({fn_index, static_cast<uint32_t>(fn.calls.size()), callee});
        fn.calls.push_back(std::move(ci));
        break;
      }
      case Shape::Jmp:
        parse_label_ref(fn, &Instr::b);
        break;
      case Shape::Br:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        parse_label_ref(fn, &Instr::b);
        expect(Tok::Comma, "','");
        parse_label_ref(fn, &Instr::c);
        break;
      case Shape::Switch: {
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        auto sw_idx = static_cast<uint32_t>(fn.switches.size());
        SwitchInfo sw;
        Token def_tok = expect(Tok::Ident, "block label");
        pending_switch_labels_.push_back({sw_idx, kDefaultCase, def_tok});
        expect(Tok::Comma, "','");
        expect(Tok::LBracket, "'['");
        if (!at(Tok::RBracket)) {
          do {
            int32_t key = static_cast<int32_t>(parse_imm(TypeKind::I32));
            expect(Tok::Arrow, "'->'");
            Token target_tok = expect(Tok::Ident, "block label");
            pending_switch_labels_.push_back({sw_idx, sw.cases.size(), target_tok});
            sw.cases.push_back({key, 0});
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RBracket, "']'");
        in.imm = static_cast<int64_t>(sw_idx);
        fn.switches.push_back(std::move(sw));
        break;
      }
      case Shape::Ret:
        if (in.op == Op::RetErr || in.op == Op::Throw || at(Tok::Reg)) in.a = parse_reg();
        break;
      case Shape::ConstStr:
      case Shape::Trap: {
        if (at(Tok::Error)) next();
        if (!at(Tok::String)) fail(tok(), std::format("expected string literal, found {}", describe(tok())));
        Token lit = next();
        std::size_t off = 0;
        auto bytes = decode_string_literal(lit.text, &off);
        if (!bytes) {
          Token at_err = lit;
          at_err.col += static_cast<int>(off) + 1;
          fail(at_err, bytes.error());
        }
        in.imm = intern_string(fn, std::move(*bytes));
        break;
      }
      case Shape::New: {
        Token cls = expect(Tok::Ident, "class name");
        std::vector<Type> args;
        if (at(Tok::Less)) args = parse_type_args();
        in.imm = add_member(fn, fn_index, cls, std::string(cls.text), "", std::move(args));
        if (in.op == Op::ConstObj) {  // `, k`; omitted for instance 0
          uint32_t k = 0;
          if (at(Tok::Comma)) {
            next();
            Token at_index = tok();
            k = parse_u32("instance index");
            if (k >= kMaxImmortal) fail(at_index, "instance index out of range");
          }
          in.a = static_cast<uint16_t>(k);
        }
        break;
      }
      case Shape::FieldLoad:
      case Shape::FieldStore: {
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        Token f = expect(Tok::Ident, "field reference (Class.field)");
        if (at(Tok::Less)) {  // Class<args>.field
          std::vector<Type> args = parse_type_args();
          expect_member_sep("field name");
          Token fld = expect(Tok::Ident, "field name");
          if (fld.text.find('.') != std::string_view::npos) fail(fld, "field names cannot contain '.'");
          in.imm = add_member(fn, fn_index, f, std::string(f.text), std::string(fld.text), std::move(args));
        } else {
          auto [owner, member] = split_member(f.text);
          if (owner.empty() || member.empty())
            fail(f, std::format("expected Class::field, found '{}'", f.text));
          in.imm = add_member(fn, fn_index, f, std::string(owner), std::string(member));
        }
        if (info.shape == Shape::FieldStore) {
          expect(Tok::Comma, "','");
          in.c = parse_reg();
        }
        break;
      }
      case Shape::GlobalLoad: {
        Token g = expect(Tok::Ident, "global name");
        in.imm = add_global(fn, fn_index, g, std::string(g.text));
        break;
      }
      case Shape::GlobalStore: {
        Token g = expect(Tok::Ident, "global name");
        in.imm = add_global(fn, fn_index, g, std::string(g.text));
        expect(Tok::Comma, "','");
        in.a = parse_reg();
        break;
      }
      case Shape::TypeOp: {
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        Type target = parse_type_tok();
        int32_t idx = -1;
        for (std::size_t i = 0; i < fn.type_ops.size(); ++i)
          if (fn.type_ops[i] == target) idx = static_cast<int32_t>(i);
        if (idx < 0) {
          idx = static_cast<int32_t>(fn.type_ops.size());
          fn.type_ops.push_back(target);
        }
        in.imm = idx;
        break;
      }
      case Shape::Effect:
        in.a = parse_reg();
        break;
      case Shape::RefStore:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        in.c = parse_reg();
        break;
      case Shape::ClosureNew: {
        Token callee = expect(Tok::Ident, "function name");
        CallInfo ci;
        ci.callee = std::string(callee.text);
        if (at(Tok::Less)) ci.type_args = parse_type_args();
        if (at(Tok::LBracket)) ci.sig = parse_sig_suffix();
        expect(Tok::LParen, "'('");
        if (!at(Tok::RParen)) {
          do {
            ci.args.push_back(parse_reg());
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RParen, "')'");
        in.imm = static_cast<int32_t>(fn.calls.size());
        pending_calls_.push_back({fn_index, static_cast<uint32_t>(fn.calls.size()), callee});
        fn.calls.push_back(std::move(ci));
        break;
      }
      case Shape::ClosureCap:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        in.imm = static_cast<int32_t>(parse_imm(TypeKind::I32));
        break;
      case Shape::ClosureCall: {
        in.a = parse_reg();
        CallInfo ci;
        expect(Tok::LParen, "'('");
        if (!at(Tok::RParen)) {
          do {
            ci.args.push_back(parse_reg());
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RParen, "')'");
        in.imm = static_cast<int32_t>(fn.calls.size());
        fn.calls.push_back(std::move(ci));
        break;
      }
    }

    // `-> ok, err(%e) -> err_bb` after a `.try` call.
    if (is_try_call(in.op)) {
      const auto call = static_cast<uint32_t>(in.imm);
      expect(Tok::Arrow, "'->'");
      pending_edges_.push_back({call, &CallInfo::ok_block, expect(Tok::Ident, "block label")});
      expect(Tok::Comma, "','");
      expect_keyword("err");
      expect(Tok::LParen, "'('");
      fn.calls[call].err_reg = parse_reg();
      expect(Tok::RParen, "')'");
      expect(Tok::Arrow, "'->'");
      pending_edges_.push_back({call, &CallInfo::err_block, expect(Tok::Ident, "block label")});
    }

    if (at(Tok::Bang)) {
      next();
      expect_keyword("site");
      Token n = expect(Tok::Number, "profile site id");
      uint32_t site = 0;
      auto [p, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), site);
      if (ec != std::errc() || p != n.text.data() + n.text.size() || site == 0xFFFFFFFFu)
        fail(n, std::format("invalid profile site id '{}'", n.text));
      // Legacy `!site N` annotations are parsed and ignored (docs/design/ir-v2.md D4).
    }
    expect_eol();
    skip_newlines();
    fn.blocks.back().instrs.push_back(in);
  }
};

}  // namespace

std::expected<Module, std::string> parse_module(std::string_view src, std::string_view filename,
                                                ParseOptions options) {
  try {
    Parser p(src);
    return p.parse_module(options.resolve);
  } catch (const ParseFail& f) {
    return std::unexpected(
        std::format("{}:{}:{}: error: {}", filename, f.at.line, f.at.col, f.message));
  }
}

}  // namespace kit
