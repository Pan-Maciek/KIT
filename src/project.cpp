#include "project.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <functional>
#include <set>
#include <iterator>
#include <sstream>

#include "image/image.h"
#include "zip.h"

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

namespace {

// kit.toml (`bundle == false`) or a bundle's META/module.toml (`bundle == true`).
std::expected<Manifest, std::string> parse_manifest(std::string_view src, const std::string& filename,
                                                    const fs::path& dir, bool bundle) {
  auto doc = parse_toml(src, filename);
  if (!doc) return std::unexpected(doc.error());
  auto err = [&](std::string msg) { return std::unexpected(std::format("{}: error: {}", filename, msg)); };

  Manifest m;
  m.dir = dir;
  m.from_bundle = bundle;
  for (const auto& [table, keys] : *doc) {
    if (table.empty() && !keys.empty()) return err("keys must be inside a table such as [module]");
    if (!table.empty() && table != "module" && table != "dependencies" && !(bundle && table == "bundle"))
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
    static const std::set<std::string> known_in_bundle = {"name", "version", "edition", "kind"};
    if (!(bundle ? known_in_bundle : known).contains(key)) return err(std::format("unknown key '{}' in [module]", key));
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
  if (bundle) {
    if (m.kind != "library") return err("a bundle must hold a library");
    const TomlValue* format = nullptr;
    if (doc->contains("bundle") && doc->at("bundle").contains("format")) format = &doc->at("bundle").at("format");
    if (!format || format->kind != TomlValue::Kind::Integer)
      return err("[bundle] needs an integer 'format'");
    if (format->text != std::to_string(kBundleFormat))
      return err(std::format("bundle format {} is not supported (this kit reads format {})", format->text, kBundleFormat));
  }

  if (doc->contains("dependencies")) {
    for (const auto& [name, value] : doc->at("dependencies")) {
      if (bundle) {
        if (value.kind != TomlValue::Kind::Table || !value.fields.contains("version") || value.fields.size() != 1)
          return err(std::format("dependency '{}' must be {{ version = \"...\" }}", name));
        m.bundle_deps.emplace_back(name, value.fields.at("version"));
        continue;
      }
      if (value.kind != TomlValue::Kind::Table || !value.fields.contains("path") || value.fields.size() != 1)
        return err(std::format("dependency '{}' must be {{ path = \"...\" }} (only local paths are supported)", name));
      m.deps.emplace_back(name, dir / value.fields.at("path"));
    }
  }
  return m;
}

std::string toml_string(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

std::string as_text(const std::vector<uint8_t>& data) { return {data.begin(), data.end()}; }
std::vector<uint8_t> as_bytes(std::string_view s) { return {s.begin(), s.end()}; }

}  // namespace

std::expected<Manifest, std::string> read_manifest(const fs::path& dir) {
  fs::path file = dir / "kit.toml";
  std::string src;
  if (!read_text(file, src)) return std::unexpected(std::format("error: cannot read '{}'", file.string()));
  return parse_manifest(src, file.string(), dir, false);
}

// --- bundles ------------------------------------------------------------------------

bool is_bundle_path(const fs::path& path) {
  std::error_code ec;
  return path.extension() == ".klib" && fs::is_regular_file(path, ec);
}

std::expected<Manifest, std::string> read_bundle(const fs::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::unexpected(std::format("error: cannot read '{}'", path.string()));
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  auto bad = [&](std::string msg) { return std::unexpected(std::format("{}: error: {}", path.string(), msg)); };
  auto entries = zip::read(bytes);
  if (!entries) return bad(entries.error());

  const zip::Entry* meta = nullptr;
  const zip::Entry* image = nullptr;
  for (const zip::Entry& e : *entries) {
    if (e.name == "META/module.toml") meta = &e;
    else if (e.name == "module.kimg") image = &e;
  }
  if (!meta) return bad("missing META/module.toml");
  auto m = parse_manifest(as_text(meta->data), path.string() + "!/META/module.toml", path, true);
  if (!m) return std::unexpected(m.error());
  if (!image) return bad("missing module.kimg");
  auto part = image::load(image->data, image::LoadOptions{.link = false});
  if (!part) return bad("module.kimg: " + part.error());
  m->prebuilt = std::move(*part);
  for (const zip::Entry& e : *entries) {
    if (e.name.starts_with("src/") && e.name.ends_with(".k"))
      m->bundle_sources.push_back({path.string() + "!/" + e.name, as_text(e.data), m->name});
  }
  return m;
}

std::vector<uint8_t> write_bundle(const Project& project, const Module& part) {
  const Manifest& m = project.root;
  std::string meta = std::format("[bundle]\nformat = {}\n\n[module]\nname = {}\nversion = {}\n", kBundleFormat,
                                 toml_string(m.name), toml_string(m.version));
  if (!m.edition.empty()) meta += std::format("edition = {}\n", toml_string(m.edition));
  meta += std::format("kind = {}\n", toml_string(m.kind));
  std::vector<std::pair<std::string, std::string>> deps;  // name -> version
  for (const auto& [dep_name, _] : m.deps) {
    for (const Manifest& d : project.modules)
      if (d.name == dep_name) deps.emplace_back(dep_name, d.version);
  }
  if (!deps.empty()) {
    meta += "\n[dependencies]\n";
    for (const auto& [name, version] : deps) meta += std::format("{} = {{ version = {} }}\n", name, toml_string(version));
  }

  std::vector<zip::Entry> entries;
  entries.push_back({"META/module.toml", as_bytes(meta)});
  entries.push_back({"module.kimg", image::save(part, image::SaveOptions{.part = true})});
  for (std::size_t i = 0; i < project.files.size(); ++i) {
    if (project.file_dirs[i].empty()) continue;  // not one of the root's sources
    std::error_code ec;
    fs::path rel = fs::relative(project.files[i].filename, m.dir / project.file_dirs[i], ec);
    entries.push_back({"src/" + rel.generic_string(), as_bytes(project.files[i].source)});
  }
  return zip::write(entries);
}

// --- projects -----------------------------------------------------------------------

bool is_project_path(const fs::path& path) {
  std::error_code ec;
  if (path.filename() == "kit.toml") return fs::is_regular_file(path, ec);
  return fs::is_directory(path, ec) && fs::is_regular_file(path / "kit.toml", ec);
}

std::expected<Project, std::string> load_project(const fs::path& path, bool with_tests) {
  fs::path root_dir = path.filename() == "kit.toml" ? path.parent_path() : path;
  if (root_dir.empty()) root_dir = ".";

  std::vector<Manifest> loaded;
  std::map<std::string, fs::path> dir_of;  // module name -> canonical dir (or bundle file)
  std::vector<std::string> stack;

  std::function<std::expected<void, std::string>(const fs::path&, const std::string*)> visit =
      [&](const fs::path& dir, const std::string* expected_name) -> std::expected<void, std::string> {
    auto m = expected_name && is_bundle_path(dir) ? read_bundle(dir) : read_manifest(dir);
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
    loaded.push_back(std::move(*m));
    return {};
  };
  if (auto r = visit(root_dir, nullptr); !r) return std::unexpected(r.error());

  // A bundle names its dependencies only; another module of the project must provide each.
  std::map<std::string, const Manifest*> by_name;
  for (const Manifest& m : loaded) by_name[m.name] = &m;
  auto deps_of = [](const Manifest& m) {
    std::vector<std::string> names;
    for (const auto& [n, _] : m.deps) names.push_back(n);
    for (const auto& [n, _] : m.bundle_deps) names.push_back(n);
    return names;
  };
  for (const Manifest& m : loaded) {
    for (const auto& [dep, version] : m.bundle_deps) {
      if (!by_name.contains(dep))
        return std::unexpected(std::format(
            "error: bundle '{}' needs module '{}' (version {}), which is not part of this project; add it to [dependencies]",
            m.dir.string(), dep, version));
    }
  }
  // Dependencies first, the root last; bundles can only now close a cycle.
  Project project;
  std::set<std::string> done;
  stack.clear();
  std::function<std::expected<void, std::string>(const Manifest&)> order =
      [&](const Manifest& m) -> std::expected<void, std::string> {
    if (done.contains(m.name)) return {};
    if (std::ranges::find(stack, m.name) != stack.end()) {
      std::string cycle;
      for (auto it = std::ranges::find(stack, m.name); it != stack.end(); ++it) cycle += *it + " -> ";
      return std::unexpected(std::format("error: module dependency cycle: {}{}", cycle, m.name));
    }
    stack.push_back(m.name);
    for (const std::string& d : deps_of(m))
      if (auto r = order(*by_name.at(d)); !r) return r;
    stack.pop_back();
    done.insert(m.name);
    project.modules.push_back(m);
    return {};
  };
  if (auto r = order(loaded.back()); !r) return std::unexpected(r.error());
  project.root = project.modules.back();

  for (std::size_t mi = 0; mi < project.modules.size(); ++mi) {
    const Manifest& m = project.modules[mi];
    project.specs.push_back({m.name, deps_of(m)});
    if (m.from_bundle) {
      for (const SourceFile& f : m.bundle_sources) {
        project.files.push_back(f);
        project.file_dirs.emplace_back();
      }
      continue;
    }

    bool is_root = mi + 1 == project.modules.size();
    std::vector<std::string> dirs = m.sources;
    if (with_tests && is_root) dirs.insert(dirs.end(), m.tests.begin(), m.tests.end());
    for (std::size_t di = 0; di < dirs.size(); ++di) {
      bool is_test_dir = di >= m.sources.size();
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
        project.file_dirs.push_back(is_root && !is_test_dir ? dirs[di] : std::string());
      }
    }
  }
  // A test build also compiles the assertion library, which only the root sees.
  if (with_tests) {
    project.specs.back().deps.emplace_back(kTestModule);
    Manifest lib;
    lib.name = kTestModule;
    project.modules.insert(project.modules.begin(), std::move(lib));
    project.specs.insert(project.specs.begin(), {std::string(kTestModule), {}});
    std::vector<SourceFile> lib_files = test_library_files();
    project.file_dirs.insert(project.file_dirs.begin(), lib_files.size(), std::string());
    project.files.insert(project.files.begin(), lib_files.begin(), lib_files.end());
  }
  return project;
}

}  // namespace kit
