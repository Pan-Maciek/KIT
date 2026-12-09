#include "ir/parser.h"

#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <unordered_map>
#include <vector>

#include "ir/lexer.h"

namespace kit {

namespace {

// Grammar (see docs/ir.md):
//
//   module    := NL* (function NL*)* EOF
//   function  := 'fun' IDENT '(' [param (',' param)*] ')' [':' type] NL
//                ('regs' param (',' param)* NL)*
//                block+
//                'end' (NL | EOF)
//   param     := REG ':' type
//   block     := IDENT ':' NL (instr NL)*
//   instr     := [REG '='] OPCODE operands ['!' 'site' NUMBER]

struct ParseFail {
  Token at;
  std::string message;
};

class Parser {
 public:
  explicit Parser(std::string_view src) : toks_(tokenize(src)) {}

  Module parse_module() {
    Module m;
    std::unordered_map<std::string, Token> fn_names;
    skip_newlines();
    while (!at(Tok::Eof)) {
      Token name_tok;
      Function fn = parse_function(name_tok, static_cast<uint32_t>(m.functions.size()));
      if (fn_names.contains(fn.name)) fail(name_tok, std::format("duplicate function '{}'", fn.name));
      fn_names.emplace(fn.name, name_tok);
      m.functions.push_back(std::move(fn));
      skip_newlines();
    }
    // Resolve calls now that every function is known.
    for (const PendingCall& pc : pending_calls_) {
      CallInfo& ci = m.functions[pc.fn].calls[pc.call];
      ci.callee_index = m.index_of(ci.callee);
      if (ci.callee_index == kUnresolved)
        fail(pc.at, std::format("call to unknown function '{}'", ci.callee));
    }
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

  std::vector<Token> toks_;
  std::size_t pos_ = 0;
  std::vector<PendingCall> pending_calls_;

  // Per-function state.
  std::unordered_map<std::string_view, Reg> regs_;
  std::unordered_map<std::string_view, BlockId> labels_;
  std::vector<PendingLabel> pending_labels_;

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
  void skip_newlines() {
    while (at(Tok::Newline)) next();
  }

  Type parse_type_tok() {
    Token t = expect(Tok::Ident, "type");
    auto ty = parse_type(t.text);
    if (!ty) fail(t, std::format("unknown type '{}'", t.text));
    return *ty;
  }

  void declare_reg(Function& fn, const Token& name, Type type) {
    if (type.is_void()) fail(name, "registers cannot have type void");
    if (regs_.contains(name.text)) fail(name, std::format("duplicate register '%{}'", name.text));
    if (fn.regs.size() >= kMaxRegs) fail(name, "too many registers");
    regs_.emplace(name.text, static_cast<Reg>(fn.regs.size()));
    fn.regs.push_back({std::string(name.text), type});
  }

  Function parse_function(Token& name_tok, uint32_t fn_index) {
    regs_.clear();
    labels_.clear();
    pending_labels_.clear();

    Function fn;
    expect_keyword("fun");
    name_tok = expect(Tok::Ident, "function name");
    fn.name = std::string(name_tok.text);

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
      fn.ret = parse_type_tok();
    }
    expect_eol();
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
    Token end_tok = tok();
    next();  // 'end'
    expect_eol();

    if (fn.blocks.empty()) fail(end_tok, std::format("function '{}' has no blocks", fn.name));
    for (const PendingLabel& pl : pending_labels_) {
      auto it = labels_.find(pl.at.text);
      if (it == labels_.end()) fail(pl.at, std::format("unknown block label '{}'", pl.at.text));
      fn.blocks[pl.block].instrs[pl.instr].*pl.field = it->second;
    }
    return fn;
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
  void parse_operand_b(Instr& in, TypeKind t) {
    if (at(Tok::Reg)) {
      in.b = parse_reg();
    } else {
      in.flags |= kImmB;
      in.imm = parse_imm(t);
    }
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
    auto op = op_from_name(op_tok.text);
    if (!op) fail(op_tok, std::format("unknown opcode '{}'", op_tok.text));
    in.op = *op;
    const OpInfo& info = op_info(in.op);

    bool needs_dst = info.shape == Shape::Const || info.shape == Shape::Mov ||
                     info.shape == Shape::Unary || info.shape == Shape::Binary;
    bool allows_dst = needs_dst || info.shape == Shape::Call;
    if (needs_dst && in.dst == kNoReg)
      fail(op_tok, std::format("'{}' needs a destination register ('%r = {} ...')", info.name, info.name));
    if (!allows_dst && in.dst != kNoReg)
      fail(start, std::format("'{}' does not produce a value", info.name));

    // Branch-target fixups record the instruction's position before push.
    switch (info.shape) {
      case Shape::Const:
        if (in.op != Op::ConstNull) in.imm = parse_imm(info.result);
        break;
      case Shape::Mov:
      case Shape::Unary:
        in.a = parse_reg();
        break;
      case Shape::Binary:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        parse_operand_b(in, info.b);
        break;
      case Shape::Store:
        in.a = parse_reg();
        expect(Tok::Comma, "','");
        parse_operand_b(in, info.b);
        expect(Tok::Comma, "','");
        in.c = parse_reg();
        break;
      case Shape::Call: {
        Token callee = expect(Tok::Ident, "function name");
        CallInfo ci;
        ci.callee = std::string(callee.text);
        expect(Tok::LParen, "'('");
        if (!at(Tok::RParen)) {
          do {
            ci.args.push_back(parse_reg());
          } while (at(Tok::Comma) && (next(), true));
        }
        expect(Tok::RParen, "')'");
        in.imm = static_cast<int64_t>(fn.calls.size());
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
      case Shape::Ret:
        if (at(Tok::Reg)) in.a = parse_reg();
        break;
    }

    if (at(Tok::Bang)) {
      next();
      expect_keyword("site");
      Token n = expect(Tok::Number, "profile site id");
      uint32_t site = 0;
      auto [p, ec] = std::from_chars(n.text.data(), n.text.data() + n.text.size(), site);
      if (ec != std::errc() || p != n.text.data() + n.text.size() || site == kNoSite)
        fail(n, std::format("invalid profile site id '{}'", n.text));
      in.site = site;
    }
    expect_eol();
    skip_newlines();
    fn.blocks.back().instrs.push_back(in);
  }
};

}  // namespace

std::expected<Module, std::string> parse_module(std::string_view src, std::string_view filename) {
  try {
    Parser p(src);
    return p.parse_module();
  } catch (const ParseFail& f) {
    return std::unexpected(
        std::format("{}:{}:{}: error: {}", filename, f.at.line, f.at.col, f.message));
  }
}

}  // namespace kit
