#include "project.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

namespace kit {

namespace fs = std::filesystem;

namespace {

// --- TOML subset -------------------------------------------------------------------

class TomlParser {
 public:
  TomlParser(std::string_view src, std::string_view filename) : src_(src), filename_(filename) {}

  std::expected<TomlDocument, std::string> parse() {
    TomlDocument doc;
    std::string table;
    doc[table];
    while (pos_ < src_.size()) {
      skip_space();
      if (at_line_end()) {
        if (!next_line()) break;
        continue;
      }
      if (src_[pos_] == '[') {
        ++pos_;
        skip_space();
        std::size_t start = pos_;
        while (pos_ < src_.size() && src_[pos_] != ']' && src_[pos_] != '\n') ++pos_;
        if (pos_ >= src_.size() || src_[pos_] != ']') return fail("expected ']' to close the table header");
        table = trim(src_.substr(start, pos_ - start));
        if (table.empty()) return fail("empty table name");
        ++pos_;
        if (doc.contains(table) && !doc[table].empty()) return fail(std::format("table '[{}]' is defined twice", table));
        doc[table];
      } else {
        auto key = parse_key();
        if (!key) return std::unexpected(key.error());
        skip_space();
        if (pos_ >= src_.size() || src_[pos_] != '=') return fail(std::format("expected '=' after key '{}'", *key));
        ++pos_;
        skip_space();
        auto value = parse_value();
        if (!value) return std::unexpected(value.error());
        if (doc[table].contains(*key)) return fail(std::format("key '{}' is defined twice", *key));
        doc[table][*key] = std::move(*value);
      }
      skip_space();
      if (!at_line_end()) return fail("unexpected text after the value");
      if (!next_line()) break;
    }
    return doc;
  }

 private:
  std::unexpected<std::string> fail(std::string msg) const {
    return std::unexpected(std::format("{}:{}: error: {}", filename_, line_, msg));
  }

  static std::string trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
  }

  void skip_space() {
    while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r')) ++pos_;
  }

  bool at_line_end() const { return pos_ >= src_.size() || src_[pos_] == '\n' || src_[pos_] == '#'; }

  // Skips the rest of the line (a comment); false at the end of input.
  bool next_line() {
    while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
    if (pos_ >= src_.size()) return false;
    ++pos_;
    ++line_;
    return true;
  }

  static bool is_bare_key_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
  }

  std::expected<std::string, std::string> parse_key() {
    if (pos_ < src_.size() && src_[pos_] == '"') return parse_string();
    std::size_t start = pos_;
    while (pos_ < src_.size() && is_bare_key_char(src_[pos_])) ++pos_;
    if (pos_ == start) return fail("expected a key");
    return std::string(src_.substr(start, pos_ - start));
  }

  std::expected<std::string, std::string> parse_string() {
    ++pos_;  // opening quote
    std::string out;
    while (pos_ < src_.size() && src_[pos_] != '"') {
      char c = src_[pos_++];
      if (c == '\n') return fail("unterminated string");
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos_ >= src_.size()) break;
      char e = src_[pos_++];
      switch (e) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        default: return fail(std::format("unsupported escape '\\{}' in a string", e));
      }
    }
    if (pos_ >= src_.size()) return fail("unterminated string");
    ++pos_;  // closing quote
    return out;
  }

  std::expected<TomlValue, std::string> parse_value() {
    TomlValue v;
    if (pos_ >= src_.size()) return fail("expected a value");
    char c = src_[pos_];
    if (c == '"') {
      auto s = parse_string();
      if (!s) return std::unexpected(s.error());
      v.kind = TomlValue::Kind::String;
      v.text = std::move(*s);
      return v;
    }
    if (c == '[') {
      ++pos_;
      v.kind = TomlValue::Kind::Array;
      for (;;) {
        skip_space();
        if (pos_ < src_.size() && src_[pos_] == ']') {
          ++pos_;
          return v;
        }
        if (pos_ >= src_.size() || src_[pos_] != '"') return fail("arrays may only contain strings (on one line)");
        auto s = parse_string();
        if (!s) return std::unexpected(s.error());
        v.items.push_back(std::move(*s));
        skip_space();
        if (pos_ < src_.size() && src_[pos_] == ',') ++pos_;
        else if (pos_ >= src_.size() || src_[pos_] != ']') return fail("expected ',' or ']' in an array");
      }
    }
    if (c == '{') {
      ++pos_;
      v.kind = TomlValue::Kind::Table;
      for (;;) {
        skip_space();
        if (pos_ < src_.size() && src_[pos_] == '}') {
          ++pos_;
          return v;
        }
        auto key = parse_key();
        if (!key) return std::unexpected(key.error());
        skip_space();
        if (pos_ >= src_.size() || src_[pos_] != '=') return fail(std::format("expected '=' after key '{}'", *key));
        ++pos_;
        skip_space();
        if (pos_ >= src_.size() || src_[pos_] != '"') return fail("inline tables may only contain strings");
        auto s = parse_string();
        if (!s) return std::unexpected(s.error());
        if (v.fields.contains(*key)) return fail(std::format("key '{}' is defined twice", *key));
        v.fields[*key] = std::move(*s);
        skip_space();
        if (pos_ < src_.size() && src_[pos_] == ',') ++pos_;
        else if (pos_ >= src_.size() || src_[pos_] != '}') return fail("expected ',' or '}' in an inline table");
      }
    }
    std::size_t start = pos_;
    while (pos_ < src_.size() && !std::isspace(static_cast<unsigned char>(src_[pos_])) && src_[pos_] != '#') ++pos_;
    std::string word(src_.substr(start, pos_ - start));
    if (word == "true" || word == "false") {
      v.kind = TomlValue::Kind::Boolean;
      v.text = word;
      return v;
    }
    bool digits = !word.empty();
    for (std::size_t i = 0; i < word.size(); ++i) {
      char d = word[i];
      if (!(std::isdigit(static_cast<unsigned char>(d)) || (i == 0 && (d == '-' || d == '+') && word.size() > 1))) digits = false;
    }
    if (digits) {
      v.kind = TomlValue::Kind::Integer;
      v.text = word;
      return v;
    }
    return fail(std::format("unsupported value '{}'", word));
  }

  std::string_view src_;
  std::string filename_;
  std::size_t pos_ = 0;
  int line_ = 1;
};

bool read_text(const fs::path& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

bool valid_module_name(std::string_view s) {
  if (s.empty()) return false;
  if (!std::isalpha(static_cast<unsigned char>(s[0]))) return false;
  return std::ranges::all_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; });
}

}  // namespace

std::expected<TomlDocument, std::string> parse_toml(std::string_view src, std::string_view filename) {
  return TomlParser(src, filename).parse();
}

// --- manifests ----------------------------------------------------------------------

std::expected<Manifest, std::string> read_manifest(const fs::path& dir) {
  fs::path file = dir / "kit.toml";
  std::string src;
  if (!read_text(file, src)) return std::unexpected(std::format("error: cannot read '{}'", file.string()));
  auto doc = parse_toml(src, file.string());
  if (!doc) return std::unexpected(doc.error());
  auto err = [&](std::string msg) { return std::unexpected(std::format("{}: error: {}", file.string(), msg)); };

  Manifest m;
  m.dir = dir;
  for (const auto& [table, keys] : *doc) {
    if (table.empty() && !keys.empty()) return err("keys must be inside a table such as [module]");
    if (!table.empty() && table != "module" && table != "dependencies")
      return err(std::format("unknown table '[{}]'", table));
  }
  if (!doc->contains("module")) return err("missing table [module]");
  auto get_string = [&](const std::string& key, std::string& out) -> std::expected<void, std::string> {
    const auto& t = doc->at("module");
    auto it = t.find(key);
    if (it == t.end()) return {};
    if (it->second.kind != TomlValue::Kind::String) return err(std::format("'{}' must be a string", key));
    out = it->second.text;
    return {};
  };
  auto get_list = [&](const std::string& key, std::vector<std::string>& out) -> std::expected<void, std::string> {
    const auto& t = doc->at("module");
    auto it = t.find(key);
    if (it == t.end()) return {};
    if (it->second.kind != TomlValue::Kind::Array) return err(std::format("'{}' must be an array of strings", key));
    out = it->second.items;
    return {};
  };
  for (const auto& [key, _] : doc->at("module")) {
    static const std::set<std::string> known = {"name", "version", "edition", "kind", "sources", "tests"};
    if (!known.contains(key)) return err(std::format("unknown key '{}' in [module]", key));
  }
  if (auto r = get_string("name", m.name); !r) return std::unexpected(r.error());
  if (auto r = get_string("version", m.version); !r) return std::unexpected(r.error());
  if (auto r = get_string("edition", m.edition); !r) return std::unexpected(r.error());
  if (auto r = get_string("kind", m.kind); !r) return std::unexpected(r.error());
  if (auto r = get_list("sources", m.sources); !r) return std::unexpected(r.error());
  if (auto r = get_list("tests", m.tests); !r) return std::unexpected(r.error());
  if (m.name.empty()) return err("[module] needs a 'name'");
  if (!valid_module_name(m.name) || m.name == "std" || m.name == "app")
    return err(std::format("invalid module name '{}' (letters, digits, '_' and '-'; not 'std' or 'app')", m.name));
  if (m.kind != "app" && m.kind != "library") return err(std::format("'kind' must be \"app\" or \"library\", not \"{}\"", m.kind));

  if (doc->contains("dependencies")) {
    for (const auto& [name, value] : doc->at("dependencies")) {
      if (value.kind != TomlValue::Kind::Table || !value.fields.contains("path") || value.fields.size() != 1)
        return err(std::format("dependency '{}' must be {{ path = \"...\" }} (only local paths are supported)", name));
      m.deps.emplace_back(name, dir / value.fields.at("path"));
    }
  }
  return m;
}

bool is_project_path(const fs::path& path) {
  std::error_code ec;
  if (path.filename() == "kit.toml") return fs::is_regular_file(path, ec);
  return fs::is_directory(path, ec) && fs::is_regular_file(path / "kit.toml", ec);
}

std::expected<Project, std::string> load_project(const fs::path& path, bool with_tests) {
  fs::path root_dir = path.filename() == "kit.toml" ? path.parent_path() : path;
  if (root_dir.empty()) root_dir = ".";

  Project project;
  std::map<std::string, fs::path> dir_of;  // module name -> canonical dir
  std::vector<std::string> stack;

  std::function<std::expected<void, std::string>(const fs::path&, const std::string*)> visit =
      [&](const fs::path& dir, const std::string* expected_name) -> std::expected<void, std::string> {
    auto m = read_manifest(dir);
    if (!m) return std::unexpected(m.error());
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(dir, ec);
    if (expected_name && m->name != *expected_name)
      return std::unexpected(std::format(
          "error: dependency '{}' points to '{}', whose module is named '{}' (dependencies cannot be renamed)",
          *expected_name, dir.string(), m->name));
    if (std::ranges::find(stack, m->name) != stack.end()) {
      std::string cycle;
      for (auto it = std::ranges::find(stack, m->name); it != stack.end(); ++it) cycle += *it + " -> ";
      return std::unexpected(std::format("error: module dependency cycle: {}{}", cycle, m->name));
    }
    if (auto it = dir_of.find(m->name); it != dir_of.end()) {
      if (it->second != canon)
        return std::unexpected(std::format("error: two different modules are named '{}': '{}' and '{}'", m->name,
                                           it->second.string(), canon.string()));
      return {};  // already loaded
    }
    stack.push_back(m->name);
    for (const auto& [dep_name, dep_dir] : m->deps) {
      if (auto r = visit(dep_dir, &dep_name); !r) return r;
    }
    stack.pop_back();
    dir_of[m->name] = canon;
    project.modules.push_back(std::move(*m));
    return {};
  };
  if (auto r = visit(root_dir, nullptr); !r) return std::unexpected(r.error());
  project.root = project.modules.back();

  for (std::size_t mi = 0; mi < project.modules.size(); ++mi) {
    const Manifest& m = project.modules[mi];
    ModuleSpec spec{m.name, {}};
    for (const auto& [dep_name, _] : m.deps) spec.deps.push_back(dep_name);
    project.specs.push_back(std::move(spec));

    std::vector<std::string> dirs = m.sources;
    if (with_tests && mi + 1 == project.modules.size()) dirs.insert(dirs.end(), m.tests.begin(), m.tests.end());
    bool is_test_dir = false;
    for (std::size_t di = 0; di < dirs.size(); ++di) {
      is_test_dir = di >= m.sources.size();
      fs::path d = m.dir / dirs[di];
      std::error_code ec;
      if (!fs::is_directory(d, ec)) {
        if (is_test_dir) continue;  // a module without tests
        return std::unexpected(std::format("error: module '{}': source directory '{}' does not exist", m.name, d.string()));
      }
      std::vector<fs::path> found;
      for (const auto& entry : fs::recursive_directory_iterator(d, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".k") found.push_back(entry.path());
      }
      if (ec) return std::unexpected(std::format("error: cannot list '{}': {}", d.string(), ec.message()));
      std::ranges::sort(found);
      for (const fs::path& p : found) {
        std::string src;
        if (!read_text(p, src)) return std::unexpected(std::format("error: cannot read '{}'", p.string()));
        project.files.push_back({p.string(), std::move(src), m.name});
      }
    }
  }
  return project;
}

}  // namespace kit
