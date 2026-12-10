// Recursive-descent parser with Pratt-style binary expressions.
//
// Newlines: the lexer marks each token with `nl_before`. Inside `{ }` a
// newline ends a statement unless the next token cannot start one (`else`,
// `.`, `&&`, `||`, ...); inside `( )` newlines are insignificant. A stack of
// flags (`nl_ignored_`) tracks which of the two applies.
//
// Precedence (Kotlin), from loosest to tightest:
//   ||   &&   == !=   < > <= >=   in !in   (elvis)   infix calls   .. ..<
//   + -   * / %   prefix - + ! ++ --   postfix . () ++ --

#include "front/parser.h"

#include <format>
#include <utility>

namespace kit::front {

namespace {

struct ParseError {};

enum Prec : int {
  kPrecNone = 0,
  kPrecDisj,
  kPrecConj,
  kPrecEquality,
  kPrecComparison,
  kPrecNamedCheck,
  kPrecElvis,
  kPrecInfix,
  kPrecRange,
  kPrecAdditive,
  kPrecMultiplicative,
  kPrecCast,
};

// Bound on the nesting depth of the AST, so later recursive passes (and the
// AST destructors) cannot overflow the host stack on hostile input.
constexpr int kMaxDepth = 256;

class Parser {
 public:
  Parser(const std::vector<Token>& toks, Diagnostics& d) : toks_(toks), d_(d) {}

  struct DeclMods {
    bool is_private = false;
    bool is_external = false;
    bool is_enum = false;
    bool is_open = false;
    bool is_abstract = false;
    bool is_sealed = false;
    bool is_override = false;
    bool is_final = false;
    std::string native_name;
    SourceLoc native_loc;
  };

  static bool is_supported_mod(std::string_view s) {
    return s == "private" || s == "open" || s == "abstract" || s == "sealed" || s == "enum" ||
           s == "override" || s == "final" || s == "external";
  }

  bool next_starts_decl(std::size_t ahead) const {
    Tk k = peek(ahead).kind;
    if (k == Tk::KwClass || k == Tk::KwInterface || k == Tk::KwFun || k == Tk::KwVal || k == Tk::KwVar ||
        k == Tk::KwObject)
      return true;
    return k == Tk::Ident && is_supported_mod(peek(ahead).text);
  }

  DeclMods parse_decl_mods(bool allow_external) {
    DeclMods mods;
    while (at(Tk::At)) {
      SourceLoc at_loc = cur().loc;
      advance();
      const Token& name = expect(Tk::Ident, "annotation name after '@'");
      if (name.text != "Native") fail(std::format("annotation '@{}' is not supported yet", name.text));
      expect(Tk::LParen, "after '@Native'");
      NlScope nls(*this, true);
      if (!at(Tk::StringLit)) fail("expected a string literal in '@Native(\"...\")'");
      mods.native_name = cur().str_value;
      mods.native_loc = at_loc;
      advance();
      expect(Tk::RParen, "to close '@Native(...)'");
    }
    for (;;) {
      if (at(Tk::Ident) && is_supported_mod(cur().text) && next_starts_decl(1)) {
        std::string_view m = cur().text;
        if (m == "private") {
          if (mods.is_private) fail("duplicate 'private' modifier");
          mods.is_private = true;
        } else if (m == "open") {
          if (mods.is_open) fail("duplicate 'open' modifier");
          mods.is_open = true;
        } else if (m == "abstract") {
          if (mods.is_abstract) fail("duplicate 'abstract' modifier");
          mods.is_abstract = true;
        } else if (m == "sealed") {
          if (!allow_external) fail("nested sealed types are not supported yet");
          if (mods.is_sealed) fail("duplicate 'sealed' modifier");
          mods.is_sealed = true;
        } else if (m == "enum") {
          if (!allow_external) fail("nested enum classes are not supported yet");
          if (mods.is_enum) fail("duplicate 'enum' modifier");
          mods.is_enum = true;
        } else if (m == "override") {
          if (mods.is_override) fail("duplicate 'override' modifier");
          mods.is_override = true;
        } else if (m == "final") {
          if (mods.is_final) fail("duplicate 'final' modifier");
          mods.is_final = true;
        } else if (m == "external") {
          if (!allow_external) fail("'external' is only allowed on top-level functions");
          if (mods.is_external) fail("duplicate 'external' modifier");
          mods.is_external = true;
        }
        advance();
        continue;
      }
      reject_modifiers();
      break;
    }
    return mods;
  }

  std::unique_ptr<File> parse_file() {
    auto file = std::make_unique<File>();
    while (!at(Tk::Eof)) {
      if (at(Tk::Semi)) {
        advance();
        continue;
      }
      std::size_t start = pos_;
      try {
        DeclMods mods = parse_decl_mods(/*allow_external=*/true);
        if (at(Tk::KwFun)) {
          if (mods.is_enum || mods.is_open || mods.is_abstract || mods.is_sealed || mods.is_override || mods.is_final)
            fail("inheritance modifiers are only allowed on class/interface members");
          file->funs.push_back(parse_fun(mods, /*in_interface=*/false));
        } else if (at(Tk::KwClass)) {
          if (mods.is_external || !mods.native_name.empty())
            fail("'external'/'@Native' is only allowed on functions");
          if (mods.is_override) fail("'override' is not allowed on class declarations");
          file->classes.push_back(parse_class(mods));
        } else if (at(Tk::KwInterface)) {
          if (mods.is_external || !mods.native_name.empty())
            fail("'external'/'@Native' is only allowed on functions");
          if (mods.is_enum || mods.is_open || mods.is_abstract || mods.is_override || mods.is_final)
            fail("invalid modifier on interface declaration");
          file->classes.push_back(parse_interface(mods));
        } else if (at(Tk::KwVal) || at(Tk::KwVar)) {
          if (mods.is_external || mods.is_enum || mods.is_open || mods.is_abstract || mods.is_sealed ||
              mods.is_override || mods.is_final || !mods.native_name.empty())
            fail("invalid modifier on top-level property");
          file->globals.push_back(parse_global(mods.is_private));
        } else {
          switch (cur().kind) {
            case Tk::KwObject:
              error_here("object declarations are not supported yet");
              break;
            case Tk::KwPackage: error_here("packages are not supported yet"); break;
            case Tk::Error: break;  // already reported
            default:
              error_here(std::format(
                  "expected a top-level declaration ('fun', 'class', 'interface', 'val' or 'var'), found {}",
                  describe(cur())));
          }
          throw ParseError{};
        }
      } catch (const ParseError&) {
        if (fatal_) break;
        sync_top(start);
      }
    }
    return file;
  }

 private:
  // --- token helpers -----------------------------------------------------------

  const Token& cur() const { return toks_[pos_]; }
  const Token& peek(std::size_t ahead) const {
    std::size_t i = pos_ + ahead;
    return i < toks_.size() ? toks_[i] : toks_.back();
  }
  bool at(Tk k) const { return cur().kind == k; }
  void advance() {
    if (pos_ + 1 < toks_.size()) ++pos_;
  }
  // True if a newline before the current token is significant here.
  bool nl() const { return cur().nl_before && !nl_ignored_.back(); }

  static std::string describe(const Token& t) {
    switch (t.kind) {
      case Tk::Ident: return std::format("identifier '{}'", t.text);
      case Tk::IntLit:
      case Tk::DoubleLit: return std::format("number '{}'", t.text);
      case Tk::Eof: return "end of file";
      default: return std::string(tk_name(t.kind));
    }
  }

  void error_at(SourceLoc loc, std::string msg) { d_.error(loc, std::move(msg)); }
  void error_here(std::string msg) {
    if (at(Tk::Error)) return;  // the lexer already complained about this token
    error_at(cur().loc, std::move(msg));
  }
  [[noreturn]] void fail(std::string msg) {
    error_here(std::move(msg));
    throw ParseError{};
  }
  const Token& expect(Tk k, std::string_view context = {}) {
    if (!at(k)) {
      if (context.empty()) fail(std::format("expected {}, found {}", tk_name(k), describe(cur())));
      fail(std::format("expected {} {}, found {}", tk_name(k), context, describe(cur())));
    }
    const Token& t = cur();
    advance();
    return t;
  }

  // RAII helpers.
  struct NlScope {
    Parser& p;
    NlScope(Parser& parser, bool ignore) : p(parser) { p.nl_ignored_.push_back(ignore); }
    ~NlScope() { p.nl_ignored_.pop_back(); }
    NlScope(const NlScope&) = delete;
    NlScope& operator=(const NlScope&) = delete;
  };
  struct DepthGuard {
    Parser& p;
    int extra;
    DepthGuard(Parser& parser, int add = 1) : p(parser), extra(add) {
      p.depth_ += extra;
      if (p.depth_ > kMaxDepth) {
        p.depth_ -= extra;
        p.fatal_ = true;
        p.error_at(p.cur().loc, "expression or block is nested too deeply");
        throw ParseError{};
      }
    }
    ~DepthGuard() { p.depth_ -= extra; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
  };

  // --- recovery --------------------------------------------------------------------

  // Skips to the next top-level declaration at the start of a line.
  void sync_top(std::size_t start) {
    if (pos_ == start) advance();
    while (!at(Tk::Eof) &&
           !((at(Tk::KwFun) || at(Tk::KwClass) || at(Tk::KwInterface) || at(Tk::KwVal) || at(Tk::KwVar) ||
              at(Tk::At)) &&
             (cur().nl_before || pos_ == 0)))
      advance();
  }

  // Unsupported Kotlin modifiers (soft keywords): report a clear error
  // when one starts a declaration.
  void reject_modifiers() {
    static constexpr std::string_view kModifiers[] = {
        "data",      "inner",     "public",     "internal",  "protected", "lateinit",
        "const",     "annotation", "inline",    "value",     "operator",  "infix",
        "suspend",   "tailrec",   "companion",  "vararg",    "noinline",  "crossinline",
        "expect",    "actual",
    };
    if (!at(Tk::Ident)) return;
    bool is_modifier = false;
    for (std::string_view m : kModifiers) is_modifier = is_modifier || cur().text == m;
    if (!is_modifier) return;
    Tk next = peek(1).kind;
    bool starts_decl = next == Tk::KwClass || next == Tk::KwFun || next == Tk::KwVal || next == Tk::KwVar ||
                       next == Tk::KwInterface || next == Tk::KwObject || next == Tk::Ident;
    if (!starts_decl) return;
    fail(std::format("the '{}' modifier is not supported yet", cur().text));
  }

  // Skips the rest of a broken statement: up to a newline, `;` or the closing
  // `}` of the enclosing block (balancing nested braces).
  void sync_stmt(std::size_t start) {
    if (pos_ == start && !at(Tk::RBrace) && !at(Tk::Eof)) advance();
    int depth = 0;
    while (!at(Tk::Eof)) {
      if (depth == 0) {
        if (at(Tk::RBrace)) return;
        if (at(Tk::Semi)) {
          advance();
          return;
        }
        if (cur().nl_before && pos_ != start) return;
      }
      if (at(Tk::LBrace)) ++depth;
      if (at(Tk::RBrace)) --depth;
      advance();
    }
  }

  // --- declarations ----------------------------------------------------------------

  std::unique_ptr<GlobalDecl> parse_global(bool is_private) {
    auto g = std::make_unique<GlobalDecl>();
    g->is_val = at(Tk::KwVal);
    g->is_private = is_private;
    advance();
    const Token& name = expect(Tk::Ident, "(property name)");
    g->name = std::string(name.text);
    g->loc = name.loc;
    if (at(Tk::Colon)) {
      advance();
      g->type = parse_type();
    }
    if (!at(Tk::Assign) || nl())
      fail(std::format("property '{}' must be initialized (deferred initialization is not supported yet)", g->name));
    advance();
    g->init = parse_expr();
    return g;
  }

  std::vector<TypeParam> parse_type_params() {
    std::vector<TypeParam> params;
    expect(Tk::Lt);
    NlScope nls(*this, true);
    if (at(Tk::Gt)) fail("expected a type parameter name");
    for (;;) {
      if (at(Tk::KwIn) || (at(Tk::Ident) && (cur().text == "out" || cur().text == "reified") &&
                           peek(1).kind == Tk::Ident)) {
        fail(std::format("type parameter modifier '{}' is not supported yet", cur().text));
      }
      const Token& t = expect(Tk::Ident, "(type parameter name)");
      TypeParam tp;
      tp.name = std::string(t.text);
      tp.loc = t.loc;
      if (at(Tk::Colon)) {
        advance();
        tp.bound = parse_type();
      }
      params.push_back(std::move(tp));
      if (!at(Tk::Comma)) break;
      advance();
    }
    expect(Tk::Gt, "to close the type parameter list");
    return params;
  }

  std::unique_ptr<FunDecl> parse_fun(const DeclMods& mods, bool in_interface) {
    expect(Tk::KwFun);
    auto fn = std::make_unique<FunDecl>();
    fn->is_private = mods.is_private;
    fn->is_external = mods.is_external;
    fn->is_open = mods.is_open;
    fn->is_abstract = mods.is_abstract;
    fn->is_override = mods.is_override;
    fn->is_final = mods.is_final;
    fn->native_name = mods.native_name;
    if (!mods.native_name.empty() && !mods.is_external)
      fail("'@Native' is only allowed on 'external fun' declarations");
    if (at(Tk::Lt)) fn->type_params = parse_type_params();
    const Token& name = expect(Tk::Ident, "(function name)");
    fn->name = std::string(name.text);
    fn->loc = name.loc;
    if (at(Tk::Dot)) fail("extension functions are not supported yet");
    expect(Tk::LParen);
    {
      NlScope nls(*this, true);
      while (!at(Tk::RParen)) {
        if (at(Tk::KwVal) || at(Tk::KwVar)) fail("function parameters cannot be declared with 'val' or 'var'");
        const Token& pname = expect(Tk::Ident, "(parameter name)");
        Param p;
        p.name = std::string(pname.text);
        p.loc = pname.loc;
        expect(Tk::Colon, "after parameter name");
        p.type = parse_type();
        if (at(Tk::Assign)) fail("default parameter values are not supported yet");
        fn->params.push_back(std::move(p));
        if (!at(Tk::Comma)) break;
        advance();
      }
      expect(Tk::RParen);
    }
    if (at(Tk::Colon)) {
      advance();
      fn->ret_type = parse_type();
    }
    if (fn->is_external) {
      if (at(Tk::LBrace) || at(Tk::Assign)) fail("'external' functions cannot have a body");
      return fn;
    }
    if (fn->is_abstract) {
      if (at(Tk::LBrace) || at(Tk::Assign)) fail("'abstract' functions cannot have a body");
      return fn;
    }
    if (at(Tk::LBrace)) {
      fn->body = parse_block();
    } else if (at(Tk::Assign)) {
      advance();
      fn->expr_body = true;
      fn->body = parse_expr();
    } else if (in_interface) {
      fn->is_abstract = true;
    } else {
      fail(std::format("expected function body ('{{' or '='), found {}", describe(cur())));
    }
    return fn;
  }

  void parse_supertypes(ClassDecl& cls) {
    if (!at(Tk::Colon)) return;
    advance();
    for (;;) {
      const Token& sname = expect(Tk::Ident, "(supertype name)");
      SuperTypeEntry st;
      st.name = std::string(sname.text);
      st.loc = sname.loc;
      if (at(Tk::Lt) && !nl()) {
        DepthGuard g(*this);
        advance();
        NlScope nls(*this, true);
        for (;;) {
          if (at(Tk::Star)) fail("star projections are not supported");
          st.type_args.push_back(parse_type());
          if (!at(Tk::Comma)) break;
          advance();
        }
        expect(Tk::Gt, "to close the type arguments");
      }
      if (at(Tk::LParen) && !nl()) {
        st.has_ctor_call = true;
        st.ctor_args = parse_call_args(/*check_trailing_lambda=*/false);
      }
      cls.supertypes.push_back(std::move(st));
      if (!at(Tk::Comma)) break;
      advance();
    }
  }

  // [sealed] interface Name [: Super1, Super2] [{ members }]
  std::unique_ptr<ClassDecl> parse_interface(const DeclMods& mods) {
    expect(Tk::KwInterface);
    auto cls = std::make_unique<ClassDecl>();
    cls->is_interface = true;
    cls->is_private = mods.is_private;
    cls->is_sealed = mods.is_sealed;
    const Token& name = expect(Tk::Ident, "(interface name)");
    cls->name = std::string(name.text);
    cls->loc = name.loc;
    if (at(Tk::Lt) && !nl()) cls->type_params = parse_type_params();
    if (at(Tk::LParen)) fail("an interface cannot have a constructor");
    parse_supertypes(*cls);
    if (at(Tk::LBrace)) parse_class_body(*cls);
    return cls;
  }

  // [open|abstract|sealed|enum] class Name [(params)] [: supertypes] [{ [entries ;] members }]
  std::unique_ptr<ClassDecl> parse_class(const DeclMods& mods) {
    expect(Tk::KwClass);
    auto cls = std::make_unique<ClassDecl>();
    cls->is_private = mods.is_private;
    cls->is_open = mods.is_open;
    cls->is_abstract = mods.is_abstract;
    cls->is_sealed = mods.is_sealed;
    cls->is_enum = mods.is_enum;
    int kind_count = (mods.is_open ? 1 : 0) + (mods.is_abstract ? 1 : 0) + (mods.is_sealed ? 1 : 0) +
                     (mods.is_enum ? 1 : 0) + (mods.is_final ? 1 : 0);
    if (kind_count > 1) fail("conflicting class modifiers");
    const Token& name = expect(Tk::Ident, "(class name)");
    cls->name = std::string(name.text);
    cls->loc = name.loc;
    if (at(Tk::Lt) && !nl()) {
      if (cls->is_enum) fail("enum classes cannot have type parameters");
      cls->type_params = parse_type_params();
    }
    if (at(Tk::Ident) && cur().text == "constructor")
      fail("an explicit 'constructor' keyword is not supported yet");
    if (at(Tk::LParen)) {
      advance();
      NlScope nls(*this, true);
      while (!at(Tk::RParen)) {
        bool priv = false;
        if (at(Tk::Ident) && cur().text == "private" &&
            (peek(1).kind == Tk::KwVal || peek(1).kind == Tk::KwVar)) {
          priv = true;
          advance();
        } else {
          reject_modifiers();
        }
        CtorParam p;
        p.is_private = priv;
        if (at(Tk::KwVal) || at(Tk::KwVar)) {
          p.kind = at(Tk::KwVal) ? CtorParam::Val : CtorParam::Var;
          advance();
        }
        const Token& pname = expect(Tk::Ident, "(parameter name)");
        p.name = std::string(pname.text);
        p.loc = pname.loc;
        expect(Tk::Colon, "after parameter name");
        p.type = parse_type();
        if (at(Tk::Assign)) fail("default parameter values are not supported yet");
        cls->params.push_back(std::move(p));
        if (!at(Tk::Comma)) break;
        advance();
      }
      expect(Tk::RParen, "to close the constructor parameters");
    }
    parse_supertypes(*cls);
    if (at(Tk::LBrace)) parse_class_body(*cls);
    return cls;
  }

  void parse_class_body(ClassDecl& cls) {
    expect(Tk::LBrace);
    NlScope nls(*this, false);
    if (cls.is_enum) {
      while (!at(Tk::RBrace) && !at(Tk::Semi) && !at(Tk::Eof)) {
        const Token& ename = expect(Tk::Ident, "(enum entry name)");
        EnumEntryDecl entry;
        entry.name = std::string(ename.text);
        entry.loc = ename.loc;
        if (at(Tk::LParen) && !nl()) entry.args = parse_call_args(/*check_trailing_lambda=*/false);
        if (at(Tk::LBrace)) fail("anonymous enum entry bodies are not supported yet");
        cls.enum_entries.push_back(std::move(entry));
        if (at(Tk::Comma)) {
          advance();
          continue;
        }
        if (at(Tk::Semi) || at(Tk::RBrace) || at(Tk::Eof)) break;
        fail(std::format("expected ',', ';' or '}}' after enum entry '{}', found {}",
                         cls.enum_entries.back().name, describe(cur())));
      }
      if (at(Tk::Semi)) advance();
    }
    while (!at(Tk::RBrace) && !at(Tk::Eof)) {
      if (at(Tk::Semi)) {
        advance();
        continue;
      }
      std::size_t start = pos_;
      try {
        cls.members.push_back(parse_member(cls.is_interface));
        if (!at(Tk::Semi) && !at(Tk::RBrace) && !at(Tk::Eof) && !cur().nl_before)
          fail(std::format("unexpected {}; use ';' or a newline to separate declarations", describe(cur())));
      } catch (const ParseError&) {
        if (fatal_) throw;
        sync_stmt(start);
      }
    }
    expect(Tk::RBrace, "to close the class body");
  }

  ClassMember parse_member(bool in_interface) {
    DeclMods mods = parse_decl_mods(/*allow_external=*/false);
    if (!mods.native_name.empty()) fail("'@Native' is only allowed on top-level 'external fun' declarations");
    ClassMember m;
    switch (cur().kind) {
      case Tk::KwFun:
        m.kind = ClassMember::Method;
        m.method = parse_fun(mods, in_interface);
        return m;
      case Tk::KwVal:
      case Tk::KwVar: {
        if (in_interface) fail("properties in interfaces are not supported yet");
        if (mods.is_open || mods.is_abstract || mods.is_override || mods.is_final)
          fail("property overriding is not supported yet");
        m.kind = ClassMember::Property;
        auto p = std::make_unique<PropertyDecl>();
        p->is_val = at(Tk::KwVal);
        p->is_private = mods.is_private;
        advance();
        const Token& name = expect(Tk::Ident, "(property name)");
        p->name = std::string(name.text);
        p->loc = name.loc;
        if (at(Tk::Colon)) {
          advance();
          p->type = parse_type();
        }
        if (!at(Tk::Assign) || nl())
          fail(std::format("property '{}' must be initialized (deferred initialization is not supported yet)",
                           p->name));
        advance();
        p->init = parse_expr();
        if (at(Tk::Ident) && (cur().text == "get" || cur().text == "set") && peek(1).kind == Tk::LParen)
          fail("property getters and setters are not supported yet");
        m.prop = std::move(p);
        return m;
      }
      case Tk::KwClass:
      case Tk::KwObject:
      case Tk::KwInterface: fail(std::format("nested {} declarations are not supported yet", cur().text));
      case Tk::Ident:
        if (cur().text == "init" && peek(1).kind == Tk::LBrace) {
          if (in_interface) fail("interfaces cannot have 'init' blocks");
          advance();
          m.kind = ClassMember::Init;
          m.init = parse_block();
          return m;
        }
        if (cur().text == "constructor") fail("secondary constructors are not supported yet");
        if (cur().text == "companion") fail("companion objects are not supported yet");
        break;
      default: break;
    }
    fail(std::format("expected a member declaration ('val', 'var', 'fun' or 'init'), found {}", describe(cur())));
  }

  TypeNode parse_type() {
    if (at(Tk::LParen)) fail("function types are not supported yet");
    const Token& t = expect(Tk::Ident, "(type name)");
    TypeNode tn;
    tn.name = std::string(t.text);
    tn.loc = t.loc;
    if (at(Tk::Lt) && !nl()) {
      DepthGuard g(*this);
      advance();
      NlScope nls(*this, true);
      for (;;) {
        if (at(Tk::Star)) fail("star projections are not supported");
        tn.args.push_back(parse_type());
        if (!at(Tk::Comma)) break;
        advance();
      }
      expect(Tk::Gt, "to close the type arguments");
    }
    if (at(Tk::Dot)) fail("qualified type names are not supported yet");
    if (at(Tk::Question) && !nl()) {
      tn.nullable = true;
      advance();
    }
    return tn;
  }

  // --- statements ----------------------------------------------------------------

  std::unique_ptr<BlockExpr> parse_block() {
    DepthGuard g(*this);
    auto block = std::make_unique<BlockExpr>(cur().loc);
    expect(Tk::LBrace);
    NlScope nls(*this, false);
    while (!at(Tk::RBrace) && !at(Tk::Eof)) {
      if (at(Tk::Semi)) {
        advance();
        continue;
      }
      std::size_t start = pos_;
      try {
        block->stmts.push_back(parse_stmt());
        if (!at(Tk::Semi) && !at(Tk::RBrace) && !at(Tk::Eof) && !cur().nl_before)
          fail(std::format("unexpected {}; use ';' or a newline to separate statements", describe(cur())));
      } catch (const ParseError&) {
        if (fatal_) throw;
        sync_stmt(start);
      }
    }
    block->rbrace = cur().loc;
    expect(Tk::RBrace, "to close the block");
    return block;
  }

  StmtPtr parse_stmt() {
    DepthGuard g(*this);
    switch (cur().kind) {
      case Tk::KwVal:
      case Tk::KwVar: return parse_var_decl();
      case Tk::KwWhile: return parse_while();
      case Tk::KwDo: return parse_do_while();
      case Tk::KwFor: return parse_for();
      case Tk::KwFun: fail("local functions are not supported yet");
      case Tk::KwClass:
      case Tk::KwObject:
      case Tk::KwInterface: fail(std::format("local {} declarations are not supported yet", cur().text));
      default: break;
    }
    SourceLoc loc = cur().loc;
    ExprPtr e = parse_expr();
    std::optional<BinaryOp> op;
    bool assign = true;
    switch (cur().kind) {
      case Tk::Assign: break;
      case Tk::PlusAssign: op = BinaryOp::Add; break;
      case Tk::MinusAssign: op = BinaryOp::Sub; break;
      case Tk::StarAssign: op = BinaryOp::Mul; break;
      case Tk::SlashAssign: op = BinaryOp::Div; break;
      case Tk::PercentAssign: op = BinaryOp::Rem; break;
      default: assign = false;
    }
    if (assign && !nl()) {
      auto s = std::make_unique<AssignStmt>(cur().loc);
      advance();
      s->op = op;
      s->target = std::move(e);
      s->value = parse_expr();
      return s;
    }
    auto s = std::make_unique<ExprStmt>(loc);
    s->expr = std::move(e);
    return s;
  }

  StmtPtr parse_var_decl() {
    auto s = std::make_unique<VarDeclStmt>(cur().loc);
    s->is_val = at(Tk::KwVal);
    advance();
    if (at(Tk::LParen)) fail("destructuring declarations are not supported yet");
    const Token& name = expect(Tk::Ident, "(variable name)");
    s->name = std::string(name.text);
    s->loc = name.loc;
    if (at(Tk::Colon)) {
      advance();
      s->type = parse_type();
    }
    if (!at(Tk::Assign) || nl())
      fail(std::format("variable '{}' must be initialized (deferred initialization is not supported yet)",
                       s->name));
    advance();
    s->init = parse_expr();
    return s;
  }

  // Body of if/when branches and loops: a block or a single statement.
  ExprPtr parse_control_body() {
    if (at(Tk::LBrace)) return parse_block();
    SourceLoc loc = cur().loc;
    StmtPtr s = parse_stmt();
    if (auto* es = s->as<ExprStmt>()) return std::move(es->expr);
    auto block = std::make_unique<BlockExpr>(loc);
    block->rbrace = loc;
    block->stmts.push_back(std::move(s));
    return block;
  }

  // Parenthesized condition: `( expr )`.
  ExprPtr parse_paren_cond(std::string_view what) {
    expect(Tk::LParen, std::format("after '{}'", what));
    NlScope nls(*this, true);
    ExprPtr e = parse_expr();
    expect(Tk::RParen, std::format("to close the '{}' condition", what));
    return e;
  }

  ExprPtr parse_loop_body() {
    if (at(Tk::Semi)) {  // `while (c);` -- empty body
      auto b = std::make_unique<BlockExpr>(cur().loc);
      b->rbrace = cur().loc;
      return b;
    }
    return parse_control_body();
  }

  StmtPtr parse_while() {
    auto s = std::make_unique<WhileStmt>(cur().loc);
    advance();
    s->cond = parse_paren_cond("while");
    s->body = parse_loop_body();
    return s;
  }

  StmtPtr parse_do_while() {
    auto s = std::make_unique<DoWhileStmt>(cur().loc);
    advance();
    if (at(Tk::KwWhile)) {
      auto b = std::make_unique<BlockExpr>(cur().loc);
      b->rbrace = cur().loc;
      s->body = std::move(b);
    } else {
      s->body = parse_control_body();
    }
    if (at(Tk::Semi) && peek(1).kind == Tk::KwWhile) advance();
    expect(Tk::KwWhile, "after the body of 'do'");
    s->cond = parse_paren_cond("while");
    return s;
  }

  StmtPtr parse_for() {
    auto s = std::make_unique<ForStmt>(cur().loc);
    advance();
    expect(Tk::LParen, "after 'for'");
    {
      NlScope nls(*this, true);
      if (at(Tk::KwVal) || at(Tk::KwVar)) fail("'val'/'var' is not allowed on a for-loop variable");
      if (at(Tk::LParen)) fail("destructuring in for loops is not supported yet");
      const Token& name = expect(Tk::Ident, "(loop variable)");
      s->var_name = std::string(name.text);
      s->var_loc = name.loc;
      if (at(Tk::Colon)) {
        advance();
        s->var_type = parse_type();
      }
      expect(Tk::KwIn, "in for loop");
      s->iterable = parse_expr();
      expect(Tk::RParen, "to close the for-loop header");
    }
    s->body = parse_loop_body();
    return s;
  }

  // --- expressions -----------------------------------------------------------------

  // Precedence of the binary operator starting at the current token, or
  // kPrecNone if the current token does not continue an expression.
  int infix_prec() const {
    const Token& t = cur();
    if (nl()) {
      // Kotlin lets only these operators start a continuation line.
      if (t.kind != Tk::AndAnd && t.kind != Tk::OrOr && t.kind != Tk::Elvis) return kPrecNone;
    }
    switch (t.kind) {
      case Tk::OrOr: return kPrecDisj;
      case Tk::AndAnd: return kPrecConj;
      case Tk::EqEq:
      case Tk::NotEq:
      case Tk::EqEqEq:
      case Tk::NotEqEq: return kPrecEquality;
      case Tk::Lt:
      case Tk::Gt:
      case Tk::Le:
      case Tk::Ge: return kPrecComparison;
      case Tk::KwIn:
      case Tk::KwIs: return kPrecNamedCheck;
      case Tk::Bang: {
        Tk n = peek(1).kind;
        return (n == Tk::KwIn || n == Tk::KwIs) ? kPrecNamedCheck : kPrecNone;
      }
      case Tk::Elvis: return kPrecElvis;
      case Tk::Ident: return kPrecInfix;
      case Tk::DotDot:
      case Tk::DotDotLt: return kPrecRange;
      case Tk::Plus:
      case Tk::Minus: return kPrecAdditive;
      case Tk::Star:
      case Tk::Slash:
      case Tk::Percent: return kPrecMultiplicative;
      case Tk::KwAs: return kPrecCast;
      default: return kPrecNone;
    }
  }

  ExprPtr parse_expr(int min_prec = kPrecNone) {
    DepthGuard g(*this);
    ExprPtr lhs = parse_prefix();
    int chain = 0;
    for (;;) {
      int prec = infix_prec();
      if (prec == kPrecNone || prec <= min_prec) break;
      // Left-associative chains nest to the left: count them as depth too.
      DepthGuard chain_guard(*this, ++chain);
      lhs = parse_infix(std::move(lhs), prec);
    }
    return lhs;
  }

  ExprPtr make_binary(BinaryOp op, SourceLoc loc, ExprPtr lhs, ExprPtr rhs) {
    auto b = std::make_unique<BinaryExpr>(loc, op);
    b->lhs = std::move(lhs);
    b->rhs = std::move(rhs);
    return b;
  }

  ExprPtr make_range(RangeKind k, SourceLoc loc, ExprPtr lhs, ExprPtr rhs) {
    auto r = std::make_unique<RangeExpr>(loc);
    r->range_kind = k;
    r->start = std::move(lhs);
    r->end = std::move(rhs);
    return r;
  }

  ExprPtr parse_infix(ExprPtr lhs, int prec) {
    const Token& t = cur();
    SourceLoc loc = t.loc;
    Tk kind = t.kind;
    switch (kind) {
      case Tk::Elvis: {
        advance();
        auto e = std::make_unique<ElvisExpr>(loc);
        e->lhs = std::move(lhs);
        e->rhs = parse_expr(prec);
        return e;
      }
      case Tk::KwIs: {
        advance();
        auto e = std::make_unique<IsExpr>(loc);
        e->operand = std::move(lhs);
        e->negated = false;
        e->target = parse_type();
        return e;
      }
      case Tk::Bang:
        advance();  // now at `in` or `is`
        if (at(Tk::KwIs)) {
          advance();
          auto e = std::make_unique<IsExpr>(loc);
          e->operand = std::move(lhs);
          e->negated = true;
          e->target = parse_type();
          return e;
        }
        advance();
        return make_binary(BinaryOp::NotIn, loc, std::move(lhs), parse_expr(prec));
      case Tk::KwAs: {
        advance();
        auto e = std::make_unique<CastExpr>(loc);
        e->operand = std::move(lhs);
        if (at(Tk::Question) && !nl()) {
          e->safe = true;
          advance();
        }
        e->target = parse_type();
        return e;
      }
      case Tk::Ident: {
        std::string name(t.text);
        advance();
        if (nl()) fail(std::format("expected an expression after infix function '{}'", name));
        ExprPtr rhs = parse_expr(prec);
        if (name == "until") return make_range(RangeKind::Until, loc, std::move(lhs), std::move(rhs));
        if (name == "downTo") return make_range(RangeKind::DownTo, loc, std::move(lhs), std::move(rhs));
        if (name == "step") {
          auto* r = lhs->as<RangeExpr>();
          if (!r || r->step) {
            error_at(loc, "'step' can only be applied to a range without a step");
            throw ParseError{};
          }
          r->step = std::move(rhs);
          return lhs;
        }
        auto mc = std::make_unique<MemberCallExpr>(loc);
        mc->receiver = std::move(lhs);
        mc->name = std::move(name);
        mc->name_loc = loc;
        mc->infix = true;
        mc->args.push_back(std::move(rhs));
        return mc;
      }
      default: break;
    }
    advance();
    ExprPtr rhs = parse_expr(prec);
    switch (kind) {
      case Tk::OrOr: return make_binary(BinaryOp::OrOr, loc, std::move(lhs), std::move(rhs));
      case Tk::AndAnd: return make_binary(BinaryOp::AndAnd, loc, std::move(lhs), std::move(rhs));
      case Tk::EqEq: return make_binary(BinaryOp::Eq, loc, std::move(lhs), std::move(rhs));
      case Tk::NotEq: return make_binary(BinaryOp::Ne, loc, std::move(lhs), std::move(rhs));
      case Tk::EqEqEq: return make_binary(BinaryOp::Identical, loc, std::move(lhs), std::move(rhs));
      case Tk::NotEqEq: return make_binary(BinaryOp::NotIdentical, loc, std::move(lhs), std::move(rhs));
      case Tk::Lt: return make_binary(BinaryOp::Lt, loc, std::move(lhs), std::move(rhs));
      case Tk::Gt: return make_binary(BinaryOp::Gt, loc, std::move(lhs), std::move(rhs));
      case Tk::Le: return make_binary(BinaryOp::Le, loc, std::move(lhs), std::move(rhs));
      case Tk::Ge: return make_binary(BinaryOp::Ge, loc, std::move(lhs), std::move(rhs));
      case Tk::KwIn: return make_binary(BinaryOp::In, loc, std::move(lhs), std::move(rhs));
      case Tk::DotDot: return make_range(RangeKind::Inclusive, loc, std::move(lhs), std::move(rhs));
      case Tk::DotDotLt: return make_range(RangeKind::Until, loc, std::move(lhs), std::move(rhs));
      case Tk::Plus: return make_binary(BinaryOp::Add, loc, std::move(lhs), std::move(rhs));
      case Tk::Minus: return make_binary(BinaryOp::Sub, loc, std::move(lhs), std::move(rhs));
      case Tk::Star: return make_binary(BinaryOp::Mul, loc, std::move(lhs), std::move(rhs));
      case Tk::Slash: return make_binary(BinaryOp::Div, loc, std::move(lhs), std::move(rhs));
      case Tk::Percent: return make_binary(BinaryOp::Rem, loc, std::move(lhs), std::move(rhs));
      default: break;
    }
    fail("internal parser error: unhandled operator");
  }

  ExprPtr parse_prefix() {
    SourceLoc loc = cur().loc;
    switch (cur().kind) {
      case Tk::Minus: {
        DepthGuard g(*this);
        advance();
        ExprPtr operand = parse_prefix();
        // Fold `-literal` so that `-2147483648` is an Int and `-9223372036854775808L` a Long.
        if (auto* lit = operand->as<IntLit>(); lit && !lit->negative) {
          lit->negative = true;
          lit->loc = loc;
          return operand;
        }
        if (auto* lit = operand->as<DoubleLit>()) {
          lit->value = -lit->value;
          lit->loc = loc;
          return operand;
        }
        auto u = std::make_unique<UnaryExpr>(loc, UnaryOp::Neg);
        u->operand = std::move(operand);
        return u;
      }
      case Tk::Plus:
      case Tk::Bang: {
        DepthGuard g(*this);
        UnaryOp op = at(Tk::Plus) ? UnaryOp::Plus : UnaryOp::Not;
        advance();
        auto u = std::make_unique<UnaryExpr>(loc, op);
        u->operand = parse_prefix();
        return u;
      }
      case Tk::PlusPlus:
      case Tk::MinusMinus: {
        DepthGuard g(*this);
        auto e = std::make_unique<IncDecExpr>(loc);
        e->increment = at(Tk::PlusPlus);
        e->prefix = true;
        advance();
        e->target = parse_prefix();
        return e;
      }
      default: return parse_postfix();
    }
  }

  std::vector<ExprPtr> parse_call_args(bool check_trailing_lambda = true) {
    std::vector<ExprPtr> args;
    expect(Tk::LParen);
    NlScope nls(*this, true);
    while (!at(Tk::RParen)) {
      if (at(Tk::Ident) && peek(1).kind == Tk::Assign) fail("named arguments are not supported yet");
      args.push_back(parse_expr());
      if (!at(Tk::Comma)) break;
      advance();
    }
    expect(Tk::RParen, "to close the argument list");
    if (check_trailing_lambda && at(Tk::LBrace) && !nl()) fail("trailing lambdas are not supported yet");
    return args;
  }

  ExprPtr parse_postfix() {
    ExprPtr e = parse_primary();
    int chain = 0;
    for (;;) {
      if (at(Tk::Dot) || at(Tk::QuestionDot)) {  // a newline before '.' or '?.' is allowed
        DepthGuard g(*this, ++chain);
        bool safe = at(Tk::QuestionDot);
        advance();
        const Token& name = expect(Tk::Ident, safe ? "after '?.'" : "after '.'");
        if (at(Tk::Lt) && !nl() && type_args_then_call(pos_)) {
          auto mc = std::make_unique<MemberCallExpr>(e->loc);
          mc->receiver = std::move(e);
          mc->name = std::string(name.text);
          mc->name_loc = name.loc;
          mc->safe = safe;
          advance();  // '<'
          {
            NlScope nls(*this, true);
            for (;;) {
              mc->type_args.push_back(parse_type());
              if (!at(Tk::Comma)) break;
              advance();
            }
            expect(Tk::Gt, "to close the type arguments");
          }
          mc->args = parse_call_args();
          e = std::move(mc);
          continue;
        }
        if (!at(Tk::LParen) || nl()) {
          auto me = std::make_unique<MemberExpr>(e->loc);
          me->receiver = std::move(e);
          me->name = std::string(name.text);
          me->name_loc = name.loc;
          me->safe = safe;
          e = std::move(me);
          continue;
        }
        auto mc = std::make_unique<MemberCallExpr>(e->loc);
        mc->receiver = std::move(e);
        mc->name = std::string(name.text);
        mc->name_loc = name.loc;
        mc->safe = safe;
        mc->args = parse_call_args();
        e = std::move(mc);
        continue;
      }
      if (nl()) break;
      switch (cur().kind) {
        case Tk::ColonColon: fail("callable references are not supported yet");
        case Tk::LBracket: {
          DepthGuard g(*this, ++chain);
          auto ix = std::make_unique<IndexExpr>(cur().loc);
          advance();
          NlScope nls(*this, true);
          ix->target = std::move(e);
          ix->index = parse_expr();
          if (at(Tk::Comma)) fail("indexing with several indices is not supported");
          expect(Tk::RBracket, "to close the index");
          e = std::move(ix);
          continue;
        }
        case Tk::Bang:
          if (peek(1).kind == Tk::Bang) {
            DepthGuard g(*this, ++chain);
            auto nn = std::make_unique<NotNullExpr>(cur().loc);
            advance();
            advance();
            nn->operand = std::move(e);
            e = std::move(nn);
            continue;
          }
          break;
        case Tk::LParen: {
          DepthGuard g(*this, ++chain);
          auto* name = e->as<NameExpr>();
          if (!name) fail("only named functions can be called");
          auto call = std::make_unique<CallExpr>(e->loc);
          call->callee = name->name;
          call->args = parse_call_args();
          e = std::move(call);
          continue;
        }
        case Tk::PlusPlus:
        case Tk::MinusMinus: {
          DepthGuard g(*this, ++chain);
          auto inc = std::make_unique<IncDecExpr>(cur().loc);
          inc->increment = at(Tk::PlusPlus);
          inc->prefix = false;
          inc->target = std::move(e);
          advance();
          e = std::move(inc);
          continue;
        }
        default: break;
      }
      break;
    }
    return e;
  }

  // Looks ahead from the `<` at token index `i`: true if a type argument list
  // (`<A, B<C>?>`) follows, directly followed by `(` on the same line. This
  // tells `f<T>(x)` apart from the comparison `a < b`.
  bool type_args_then_call(std::size_t i) const {
    int depth = 0;
    for (std::size_t steps = 0; steps < 256 && i < toks_.size(); ++steps, ++i) {
      switch (toks_[i].kind) {
        case Tk::Lt: ++depth; break;
        case Tk::Gt:
          if (--depth == 0)
            return i + 1 < toks_.size() && toks_[i + 1].kind == Tk::LParen && !toks_[i + 1].nl_before;
          break;
        case Tk::Ident:
        case Tk::Comma:
        case Tk::Question:
        case Tk::Dot: break;
        default: return false;
      }
    }
    return false;
  }

  // True if `t` can begin an expression (used after `return`).
  static bool starts_expr(const Token& t) {
    switch (t.kind) {
      case Tk::IntLit:
      case Tk::DoubleLit:
      case Tk::StringLit:
      case Tk::CharLit:
      case Tk::Ident:
      case Tk::KwTrue:
      case Tk::KwFalse:
      case Tk::KwNull:
      case Tk::KwThis:
      case Tk::KwSuper:
      case Tk::KwIf:
      case Tk::KwWhen:
      case Tk::KwTry:
      case Tk::KwThrow:
      case Tk::KwReturn:
      case Tk::KwBreak:
      case Tk::KwContinue:
      case Tk::LParen:
      case Tk::LBrace:
      case Tk::Minus:
      case Tk::Plus:
      case Tk::Bang:
      case Tk::PlusPlus:
      case Tk::MinusMinus:
      case Tk::Error: return true;
      default: return false;
    }
  }

  ExprPtr parse_primary() {
    const Token& t = cur();
    SourceLoc loc = t.loc;
    switch (t.kind) {
      case Tk::IntLit: {
        auto lit = std::make_unique<IntLit>(loc);
        lit->magnitude = t.int_value;
        lit->long_suffix = t.long_suffix;
        advance();
        return lit;
      }
      case Tk::DoubleLit: {
        auto lit = std::make_unique<DoubleLit>(loc);
        lit->value = t.double_value;
        advance();
        return lit;
      }
      case Tk::KwTrue:
      case Tk::KwFalse: {
        auto lit = std::make_unique<BoolLit>(loc);
        lit->value = t.kind == Tk::KwTrue;
        advance();
        return lit;
      }
      case Tk::StringLit: {
        auto lit = std::make_unique<StringLit>(loc);
        lit->value = t.str_value;
        advance();
        return lit;
      }
      case Tk::CharLit: {
        auto lit = std::make_unique<CharLit>(loc);
        lit->value = t.char_value;
        advance();
        return lit;
      }
      case Tk::KwNull: {
        advance();
        return std::make_unique<NullLit>(loc);
      }
      case Tk::KwThis: {
        advance();
        if (at(Tk::At)) fail("labeled 'this' is not supported yet");
        return std::make_unique<ThisExpr>(loc);
      }
      case Tk::Ident: {
        if (peek(1).kind == Tk::Lt && type_args_then_call(pos_ + 1)) {
          // `name<T>(args)`: a call with explicit type arguments.
          DepthGuard g(*this);
          auto call = std::make_unique<CallExpr>(loc);
          call->callee = std::string(t.text);
          advance();
          advance();  // '<'
          {
            NlScope nls(*this, true);
            for (;;) {
              call->type_args.push_back(parse_type());
              if (!at(Tk::Comma)) break;
              advance();
            }
            expect(Tk::Gt, "to close the type arguments");
          }
          call->args = parse_call_args();
          return call;
        }
        auto n = std::make_unique<NameExpr>(loc);
        n->name = std::string(t.text);
        advance();
        return n;
      }
      case Tk::LParen: {
        DepthGuard g(*this);
        advance();
        NlScope nls(*this, true);
        ExprPtr e = parse_expr();
        expect(Tk::RParen, "to close the parenthesized expression");
        return e;
      }
      case Tk::KwIf: return parse_if();
      case Tk::KwWhen: return parse_when();
      case Tk::KwReturn: {
        auto r = std::make_unique<ReturnExpr>(loc);
        advance();
        if (at(Tk::At)) fail("labeled returns are not supported yet");
        if (!nl() && starts_expr(cur())) r->value = parse_expr();
        return r;
      }
      case Tk::KwBreak:
      case Tk::KwContinue: {
        bool is_break = t.kind == Tk::KwBreak;
        advance();
        if (at(Tk::At)) fail("labeled break/continue is not supported yet");
        if (is_break) return std::make_unique<BreakExpr>(loc);
        return std::make_unique<ContinueExpr>(loc);
      }
      case Tk::LBrace: fail("lambdas are not supported yet");
      case Tk::KwSuper:
        advance();
        return std::make_unique<SuperExpr>(loc);
      case Tk::KwThrow:
      case Tk::KwTry:
      case Tk::KwObject: fail(std::format("'{}' is not supported yet", t.text));
      case Tk::KwWhile:
      case Tk::KwDo:
      case Tk::KwFor: fail(std::format("'{}' is a statement and cannot be used as an expression", t.text));
      case Tk::KwVal:
      case Tk::KwVar: fail("a declaration is not allowed here");
      case Tk::Error: throw ParseError{};  // already reported by the lexer
      default: fail(std::format("expected an expression, found {}", describe(t)));
    }
  }

  ExprPtr parse_if() {
    DepthGuard g(*this);
    auto e = std::make_unique<IfExpr>(cur().loc);
    advance();
    e->cond = parse_paren_cond("if");
    if (at(Tk::KwElse)) fail("expected a body for 'if' before 'else'");
    e->then_branch = parse_control_body();
    if (at(Tk::Semi) && peek(1).kind == Tk::KwElse) advance();
    if (at(Tk::KwElse)) {
      advance();
      e->else_branch = parse_control_body();
    }
    return e;
  }

  ExprPtr parse_when() {
    DepthGuard g(*this);
    auto e = std::make_unique<WhenExpr>(cur().loc);
    advance();
    if (at(Tk::LParen)) {
      advance();
      NlScope nls(*this, true);
      if (at(Tk::KwVal)) {
        auto v = std::make_unique<VarDeclStmt>(cur().loc);
        advance();
        const Token& name = expect(Tk::Ident, "(variable name)");
        v->name = std::string(name.text);
        v->loc = name.loc;
        if (at(Tk::Colon)) {
          advance();
          v->type = parse_type();
        }
        expect(Tk::Assign, "in 'when' subject declaration");
        v->init = parse_expr();
        e->subject_var = std::move(v);
      } else if (at(Tk::KwVar)) {
        fail("'when' subject can only be declared with 'val'");
      } else {
        e->subject = parse_expr();
      }
      expect(Tk::RParen, "to close the 'when' subject");
    }
    expect(Tk::LBrace, "to open the 'when' body");
    NlScope nls(*this, false);
    while (!at(Tk::RBrace) && !at(Tk::Eof)) {
      if (at(Tk::Semi)) {
        advance();
        continue;
      }
      WhenBranch br;
      br.loc = cur().loc;
      if (at(Tk::KwElse)) {
        br.is_else = true;
        advance();
      } else {
        for (;;) {
          WhenCond c;
          if (at(Tk::KwIn)) {
            c.kind = WhenCond::In;
            advance();
          } else if (at(Tk::Bang) && peek(1).kind == Tk::KwIn) {
            c.kind = WhenCond::NotIn;
            advance();
            advance();
          } else if (at(Tk::KwIs)) {
            c.kind = WhenCond::Is;
            advance();
            NlScope cond_nls(*this, true);
            c.type_target = parse_type();
          } else if (at(Tk::Bang) && peek(1).kind == Tk::KwIs) {
            c.kind = WhenCond::NotIs;
            advance();
            advance();
            NlScope cond_nls(*this, true);
            c.type_target = parse_type();
          }
          if (c.kind != WhenCond::Is && c.kind != WhenCond::NotIs) {
            NlScope cond_nls(*this, true);
            c.expr = parse_expr();
          }
          br.conds.push_back(std::move(c));
          if (!at(Tk::Comma)) break;
          advance();
          if (at(Tk::Arrow)) break;  // trailing comma
        }
      }
      expect(Tk::Arrow, "in 'when' branch");
      br.body = parse_control_body();
      e->branches.push_back(std::move(br));
      if (!at(Tk::Semi) && !at(Tk::RBrace) && !at(Tk::Eof) && !cur().nl_before)
        fail(std::format("unexpected {}; use ';' or a newline to separate 'when' branches", describe(cur())));
    }
    expect(Tk::RBrace, "to close the 'when' body");
    return e;
  }

  const std::vector<Token>& toks_;
  Diagnostics& d_;
  std::size_t pos_ = 0;
  std::vector<bool> nl_ignored_{false};
  int depth_ = 0;
  bool fatal_ = false;
};

}  // namespace

std::unique_ptr<File> parse(const std::vector<Token>& tokens, Diagnostics& diags) {
  return Parser(tokens, diags).parse_file();
}

}  // namespace kit::front
