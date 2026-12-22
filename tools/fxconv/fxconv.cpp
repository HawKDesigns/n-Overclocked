// fxconv - converts legacy Direct3D 9 / Xbox 360 effect files (.fx) into
// modern HLSL (Shader Model 6), compiles them with DXC to DXIL (D3D12) and
// SPIR-V (Vulkan), and writes a JSON description of the effect: its
// parameters (with constant-buffer offsets and default values), texture
// slots with sampler states, techniques, passes and render states.
//
// It runs at build time on the user's machine against the game's own shader
// files. No game shader source is part of this repository.
//
// Usage:
//   fxconv --data <data root> --out <dir> [--dxc <dxc exe>] [--keep-half-pixel]
//          <file.fx> [more.fx ...]
//
// Paths inside #include such as "DATA:Shaders/globals.inc" resolve against
// --data. Every input produces <out>/<stem>.json, <out>/<stem>.hlsl and one
// .dxil/.spv pair per unique entry point.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------- utilities

std::string ReadFile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool WriteFile(const fs::path& p, const std::string& s) {
  std::ofstream f(p, std::ios::binary);
  if (!f) return false;
  f << s;
  return bool(f);
}

std::string Lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::string Trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return s.substr(a, b - a);
}

bool IsIdent(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

uint64_t Fnv1a64(const std::string& s) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (unsigned char c : s) {
    h ^= c;
    h *= 0x100000001b3ull;
  }
  return h;
}

std::string JsonEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': break;
      case '\t': o += "\\t"; break;
      default: o += c;
    }
  }
  return o;
}

std::string Hex64(uint64_t v) {
  char b[32];
  std::snprintf(b, sizeof(b), "%016llx", (unsigned long long)v);
  return b;
}

// Replace every whole-word occurrence of `from` with `to`.
std::string ReplaceWord(const std::string& s, const std::string& from, const std::string& to) {
  std::string o;
  size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, from.size(), from) == 0 && (i == 0 || !IsIdent(s[i - 1])) &&
        (i + from.size() >= s.size() || !IsIdent(s[i + from.size()]))) {
      o += to;
      i += from.size();
    } else {
      o += s[i++];
    }
  }
  return o;
}

// Strips // and /* */ comments while keeping newlines and string literals.
std::string StripComments(const std::string& in) {
  std::string o;
  o.reserve(in.size());
  size_t i = 0;
  while (i < in.size()) {
    if (in[i] == '"') {
      size_t j = i + 1;
      while (j < in.size() && in[j] != '"' && in[j] != '\n') j += (in[j] == '\\') ? 2 : 1;
      o.append(in, i, std::min(j + 1, in.size()) - i);
      i = j + 1;
    } else if (in.compare(i, 2, "//") == 0) {
      while (i < in.size() && in[i] != '\n') ++i;
    } else if (in.compare(i, 2, "/*") == 0) {
      size_t j = in.find("*/", i + 2);
      if (j == std::string::npos) j = in.size();
      for (size_t k = i; k < j; ++k)
        if (in[k] == '\n') o += '\n';
      i = j + 2;
    } else {
      o += in[i++];
    }
  }
  return o;
}

// ---------------------------------------------------------------- includes

struct Context {
  fs::path data_root;
  std::vector<std::string> warnings;
  std::set<std::string> included;
};

fs::path ResolveInclude(const Context& ctx, const fs::path& from_dir, std::string name) {
  // Device prefixes used by the game ("DATA:", "game:", "d:").
  auto colon = name.find(':');
  if (colon != std::string::npos && colon > 1) {
    name = name.substr(colon + 1);
    while (!name.empty() && (name[0] == '/' || name[0] == '\\')) name.erase(0, 1);
    std::replace(name.begin(), name.end(), '\\', '/');
    fs::path p = ctx.data_root / name;
    if (fs::exists(p)) return p;
    // Case-insensitive fallback walk.
    fs::path cur = ctx.data_root;
    std::stringstream ss(name);
    std::string part;
    while (std::getline(ss, part, '/')) {
      bool found = false;
      if (fs::is_directory(cur)) {
        for (auto& e : fs::directory_iterator(cur)) {
          if (Lower(e.path().filename().string()) == Lower(part)) {
            cur = e.path();
            found = true;
            break;
          }
        }
      }
      if (!found) return {};
    }
    return cur;
  }
  std::replace(name.begin(), name.end(), '\\', '/');
  fs::path p = from_dir / name;
  if (fs::exists(p)) return p;
  p = ctx.data_root / name;
  if (fs::exists(p)) return p;
  return {};
}

std::string ExpandIncludes(Context& ctx, const fs::path& file, int depth = 0) {
  std::string text = ReadFile(file);
  text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
  if (depth > 16) return text;
  std::stringstream in(text);
  std::string line, out;
  while (std::getline(in, line)) {
    std::string t = Trim(line);
    if (t.rfind("#include", 0) == 0) {
      auto a = t.find('"'), b = t.rfind('"');
      if (a == std::string::npos || b <= a) a = t.find('<'), b = t.rfind('>');
      if (a != std::string::npos && b > a) {
        std::string name = t.substr(a + 1, b - a - 1);
        fs::path inc = ResolveInclude(ctx, file.parent_path(), name);
        if (inc.empty()) {
          ctx.warnings.push_back("include not found: " + name);
          out += "// missing include " + name + "\n";
          continue;
        }
        auto key = fs::weakly_canonical(inc).string();
        if (ctx.included.count(key)) continue;  // behave like #pragma once
        ctx.included.insert(key);
        out += "// begin include " + name + "\n";
        out += ExpandIncludes(ctx, inc, depth + 1);
        out += "\n// end include " + name + "\n";
        continue;
      }
    }
    out += line + "\n";
  }
  return out;
}

// ---------------------------------------------------------------- top-level split

struct Item {
  enum Kind { kPreproc, kTechnique, kStruct, kFunction, kSampler, kTexture, kGlobal, kOther } kind;
  std::string text;
};

// Splits stripped source into top-level items.
std::vector<Item> SplitTopLevel(const std::string& src) {
  std::vector<Item> items;
  size_t i = 0;
  std::string cur;
  int depth = 0;
  bool at_line_start = true;
  auto flush = [&](Item::Kind k) {
    std::string t = Trim(cur);
    if (!t.empty()) items.push_back({k, t});
    cur.clear();
  };
  while (i < src.size()) {
    char c = src[i];
    if (depth == 0 && at_line_start && Trim(cur).empty()) {
      size_t j = i;
      while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
      if (j < src.size() && src[j] == '#') {
        size_t e = src.find('\n', j);
        if (e == std::string::npos) e = src.size();
        // handle line continuations
        while (e > 0 && e < src.size() && src[e - 1] == '\\') {
          size_t n = src.find('\n', e + 1);
          e = (n == std::string::npos) ? src.size() : n;
        }
        cur = src.substr(j, e - j);
        flush(Item::kPreproc);
        i = e;
        continue;
      }
    }
    at_line_start = (c == '\n');
    cur += c;
    if (c == '{') {
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth == 0) {
        // A block ended. If what follows is ';' (struct/initializer), take it.
        size_t j = i + 1;
        while (j < src.size() && std::isspace((unsigned char)src[j])) ++j;
        std::string head = Trim(cur.substr(0, cur.find('{')));
        bool is_assign = head.find('=') != std::string::npos;
        bool is_struct = head.rfind("struct", 0) == 0;
        if (j < src.size() && src[j] == ';') {
          cur += ';';
          i = j + 1;
          flush(Item::kOther);
          continue;
        }
        if (!is_assign && !is_struct) {
          i++;
          flush(Item::kOther);
          continue;
        }
      }
    } else if (c == ';' && depth == 0) {
      i++;
      flush(Item::kOther);
      continue;
    }
    i++;
  }
  flush(Item::kOther);

  // Classify.
  for (auto& it : items) {
    if (it.kind == Item::kPreproc) continue;
    std::string t = it.text;
    std::string head = t.substr(0, t.find_first_of("{(=;:<"));
    std::stringstream hs(head);
    std::string w0;
    hs >> w0;
    std::string lw = Lower(w0);
    if (lw == "technique" || lw == "technique9" || lw == "technique10" || lw == "technique11") {
      it.kind = Item::kTechnique;
    } else if (lw == "struct") {
      it.kind = Item::kStruct;
    } else if (lw == "typedef") {
      it.kind = Item::kStruct;
    } else if (lw.rfind("sampler", 0) == 0) {
      it.kind = Item::kSampler;
    } else if (lw.rfind("texture", 0) == 0) {
      it.kind = Item::kTexture;
    } else {
      // Modifiers before the type.
      std::string rest = t;
      size_t paren = rest.find('(');
      size_t brace = rest.find('{');
      size_t eq = rest.find('=');
      if (paren != std::string::npos && brace != std::string::npos && paren < brace &&
          (eq == std::string::npos || eq > paren)) {
        it.kind = Item::kFunction;
      } else {
        // Strip storage modifiers to detect "shared texture foo;" etc.
        std::stringstream ss(t);
        std::string w;
        while (ss >> w) {
          std::string l = Lower(w);
          if (l == "shared" || l == "uniform" || l == "extern" || l == "static" || l == "const" ||
              l == "volatile")
            continue;
          if (l.rfind("texture", 0) == 0) it.kind = Item::kTexture;
          else if (l.rfind("sampler", 0) == 0) it.kind = Item::kSampler;
          else it.kind = Item::kGlobal;
          break;
        }
      }
    }
  }
  return items;
}

// ---------------------------------------------------------------- types & layout

struct Struct;
struct Type {
  std::string base;  // float, int, uint, bool, half, or struct name
  int rows = 1, cols = 1;  // vector: rows=1, cols=N. matrix: rows x cols
  bool is_matrix = false;
  const Struct* st = nullptr;
};

struct Member {
  std::string decl_type;
  Type type;
  std::string name;
  int array = 0;  // 0 = not an array
  std::string semantic;
  std::string interp;  // interpolation modifiers
};

struct Struct {
  std::string name;
  std::vector<Member> members;
  int size = 0;
};

std::map<std::string, Struct> g_structs;

std::optional<Type> ParseType(const std::string& raw) {
  std::string s = raw;
  Type t;
  std::string l = Lower(s);
  if (l == "matrix") {
    t.base = "float", t.rows = 4, t.cols = 4, t.is_matrix = true;
    return t;
  }
  if (l == "vector") {
    t.base = "float", t.cols = 4;
    return t;
  }
  static const char* bases[] = {"float", "half", "int", "uint", "bool", "double", "dword", "min16float"};
  for (const char* b : bases) {
    std::string bs = b;
    if (l.rfind(bs, 0) == 0) {
      std::string rest = l.substr(bs.size());
      t.base = (bs == "half" || bs == "double" || bs == "min16float") ? "float" : (bs == "dword" ? "uint" : bs);
      if (rest.empty()) return t;
      if (rest.size() == 1 && std::isdigit((unsigned char)rest[0])) {
        t.cols = rest[0] - '0';
        return t;
      }
      if (rest.size() == 3 && rest[1] == 'x') {
        t.rows = rest[0] - '0', t.cols = rest[2] - '0', t.is_matrix = true;
        return t;
      }
    }
  }
  auto it = g_structs.find(s);
  if (it != g_structs.end()) {
    t.base = s;
    t.st = &it->second;
    return t;
  }
  return std::nullopt;
}

int AlignUp(int v, int a) { return (v + a - 1) / a * a; }

// HLSL constant-buffer size of one element (row_major matrices, -Zpr).
int ElemSize(const Type& t) {
  if (t.st) return t.st->size;
  if (t.is_matrix) return (t.rows - 1) * 16 + t.cols * 4;
  return t.cols * 4;
}

int TotalSize(const Type& t, int array) {
  int e = ElemSize(t);
  if (array <= 0) return e;
  return AlignUp(e, 16) * (array - 1) + e;
}

bool NeedsRegisterStart(const Type& t, int array) { return t.st || t.is_matrix || array > 0; }

void LayoutStruct(Struct& s) {
  int cur = 0;
  for (auto& m : s.members) {
    int size = TotalSize(m.type, m.array);
    if (NeedsRegisterStart(m.type, m.array)) {
      cur = AlignUp(cur, 16);
    } else if ((cur % 16) + size > 16) {
      cur = AlignUp(cur, 16);
    }
    cur += size;
    if (NeedsRegisterStart(m.type, m.array)) cur = AlignUp(cur, 16);
  }
  s.size = cur;
}

// Parses a declarator list like "float4 a : COLOR0; int b[3];" inside a struct.
std::vector<Member> ParseMembers(const std::string& body, Context& ctx) {
  std::vector<Member> out;
  std::stringstream ss(body);
  std::string decl;
  while (std::getline(ss, decl, ';')) {
    decl = Trim(decl);
    if (decl.empty()) continue;
    Member m;
    std::string sem;
    auto colon = decl.find(':');
    if (colon != std::string::npos) {
      sem = Trim(decl.substr(colon + 1));
      decl = Trim(decl.substr(0, colon));
    }
    std::vector<std::string> words;
    std::stringstream ws(decl);
    std::string w;
    while (ws >> w) words.push_back(w);
    if (words.size() < 2) continue;
    std::string name = words.back();
    words.pop_back();
    std::string type = words.back();
    words.pop_back();
    for (auto& x : words) m.interp += x + " ";
    auto br = name.find('[');
    if (br != std::string::npos) {
      m.array = std::atoi(name.substr(br + 1).c_str());
      name = name.substr(0, br);
    }
    m.decl_type = type;
    m.name = name;
    m.semantic = sem;
    auto t = ParseType(type);
    if (!t) {
      ctx.warnings.push_back("unknown member type '" + type + "'");
      t = Type{"float", 1, 4};
    }
    m.type = *t;
    out.push_back(m);
  }
  return out;
}

// ---------------------------------------------------------------- constant evaluation

struct Eval {
  const std::map<std::string, std::string>& defines;
  std::string s;
  size_t p = 0;
  bool ok = true;

  void Skip() {
    while (p < s.size() && std::isspace((unsigned char)s[p])) ++p;
  }
  // Flattened list of numbers from an initializer.
  std::vector<double> List() {
    std::vector<double> v;
    Skip();
    while (p < s.size() && ok) {
      auto part = Term();
      v.insert(v.end(), part.begin(), part.end());
      Skip();
      if (p < s.size() && s[p] == ',') {
        ++p;
        continue;
      }
      break;
    }
    return v;
  }
  std::vector<double> Term() {
    Skip();
    if (p < s.size() && s[p] == '{') {
      ++p;
      auto v = List();
      Skip();
      if (p < s.size() && s[p] == '}') ++p;
      return v;
    }
    // Constructor such as float4(...)
    size_t save = p;
    std::string id;
    while (p < s.size() && IsIdent(s[p])) id += s[p++];
    Skip();
    if (!id.empty() && !std::isdigit((unsigned char)id[0]) && p < s.size() && s[p] == '(' &&
        ParseType(id)) {
      ++p;
      auto v = List();
      Skip();
      if (p < s.size() && s[p] == ')') ++p;
      return v;
    }
    p = save;
    return {Expr()};
  }
  double Expr() {
    double v = Mul();
    for (;;) {
      Skip();
      if (p < s.size() && s[p] == '+') ++p, v += Mul();
      else if (p < s.size() && s[p] == '-') ++p, v -= Mul();
      else return v;
    }
  }
  double Mul() {
    double v = Unary();
    for (;;) {
      Skip();
      if (p < s.size() && s[p] == '*') ++p, v *= Unary();
      else if (p < s.size() && s[p] == '/') {
        ++p;
        double d = Unary();
        v = d != 0 ? v / d : 0;
      } else return v;
    }
  }
  double Unary() {
    Skip();
    if (p < s.size() && s[p] == '-') return ++p, -Unary();
    if (p < s.size() && s[p] == '+') return ++p, Unary();
    return Primary();
  }
  double Primary() {
    Skip();
    if (p < s.size() && s[p] == '(') {
      ++p;
      double v = Expr();
      Skip();
      if (p < s.size() && s[p] == ')') ++p;
      return v;
    }
    if (p < s.size() && (std::isdigit((unsigned char)s[p]) || s[p] == '.')) {
      char* end = nullptr;
      double v = std::strtod(s.c_str() + p, &end);
      p = end - s.c_str();
      while (p < s.size() && (s[p] == 'f' || s[p] == 'F' || s[p] == 'h' || s[p] == 'H' || s[p] == 'u' || s[p] == 'U' || s[p] == 'l' || s[p] == 'L')) ++p;
      return v;
    }
    std::string id;
    while (p < s.size() && IsIdent(s[p])) id += s[p++];
    if (id == "true") return 1;
    if (id == "false") return 0;
    auto it = defines.find(id);
    if (it != defines.end()) {
      Eval sub{defines, it->second};
      auto v = sub.List();
      return v.empty() ? 0 : v[0];
    }
    ok = false;
    return 0;
  }
};

// ---------------------------------------------------------------- effect model

struct SamplerInfo {
  std::string name;
  std::string dim = "2D";  // 1D, 2D, 3D, CUBE
  std::string texture_param;  // effect parameter bound through sampler_state
  int slot = -1;           // register(sN) from the source, or assigned
  std::map<std::string, std::string> states;
};

struct Param {
  std::string name;
  std::string decl_type;
  Type type;
  int array = 0;
  int offset = 0;
  int size = 0;
  bool shared = false;
  std::vector<double> defaults;
  std::string decl_line;
};

struct Pass {
  std::string name;
  std::string vs, ps, vs_profile, ps_profile;
  std::vector<std::pair<std::string, std::string>> states;
};

struct Technique {
  std::string name;
  std::vector<Pass> passes;
};

std::string BlockBody(const std::string& t) {
  auto a = t.find('{');
  auto b = t.rfind('}');
  if (a == std::string::npos || b == std::string::npos || b <= a) return {};
  return t.substr(a + 1, b - a - 1);
}

std::vector<std::pair<std::string, std::string>> ParseAssignments(const std::string& body) {
  std::vector<std::pair<std::string, std::string>> out;
  std::stringstream ss(body);
  std::string st;
  while (std::getline(ss, st, ';')) {
    auto eq = st.find('=');
    if (eq == std::string::npos) continue;
    std::string k = Trim(st.substr(0, eq)), v = Trim(st.substr(eq + 1));
    if (!k.empty()) out.emplace_back(k, v);
  }
  return out;
}

Technique ParseTechnique(const std::string& text) {
  Technique t;
  std::string head = Trim(text.substr(0, text.find('{')));
  std::stringstream hs(head);
  std::string kw;
  hs >> kw >> t.name;
  auto ann = t.name.find('<');
  if (ann != std::string::npos) t.name = t.name.substr(0, ann);
  std::string body = BlockBody(text);
  size_t i = 0;
  while (true) {
    size_t p = body.find("pass", i);
    while (p != std::string::npos && ((p > 0 && IsIdent(body[p - 1])) || IsIdent(body[p + 4])))
      p = body.find("pass", p + 4);
    if (p == std::string::npos) break;
    size_t a = body.find('{', p);
    if (a == std::string::npos) break;
    int d = 0;
    size_t b = a;
    for (; b < body.size(); ++b) {
      if (body[b] == '{') ++d;
      if (body[b] == '}' && --d == 0) break;
    }
    Pass ps;
    ps.name = Trim(body.substr(p + 4, a - p - 4));
    auto pann = ps.name.find('<');
    if (pann != std::string::npos) ps.name = Trim(ps.name.substr(0, pann));
    if (ps.name.empty()) ps.name = "P" + std::to_string(t.passes.size());
    for (auto& [k, v] : ParseAssignments(body.substr(a + 1, b - a - 1))) {
      std::string lk = Lower(k);
      if (lk == "vertexshader" || lk == "pixelshader") {
        // compile vs_2_0 VS()
        std::stringstream vs(v);
        std::string c, prof, entry;
        vs >> c >> prof;
        std::getline(vs, entry);
        entry = Trim(entry);
        auto par = entry.find('(');
        if (par != std::string::npos) entry = Trim(entry.substr(0, par));
        if (Lower(c) != "compile") {
          entry = (v == "NULL" || v == "null") ? "" : v;
          prof = "";
        }
        if (lk == "vertexshader") ps.vs = entry, ps.vs_profile = prof;
        else ps.ps = entry, ps.ps_profile = prof;
      } else {
        ps.states.emplace_back(k, v);
      }
    }
    t.passes.push_back(ps);
    i = b + 1;
  }
  return t;
}

// ---------------------------------------------------------------- source rewriting

// Rewrites texture fetch intrinsics into Texture/SamplerState method calls.
std::string RewriteTexFetch(const std::string& s, std::map<std::string, SamplerInfo>& samplers,
                            Context& ctx) {
  static const char* fns[] = {"tex2Dlod", "tex2Dbias", "tex2Dproj", "tex2Dgrad", "tex2D",
                              "texCUBElod", "texCUBEbias", "texCUBE", "tex3Dlod", "tex3D",
                              "tex1Dlod", "tex1D"};
  std::string o;
  size_t i = 0;
  while (i < s.size()) {
    bool matched = false;
    if (i == 0 || !IsIdent(s[i - 1])) {
      for (const char* f : fns) {
        size_t n = std::strlen(f);
        if (s.compare(i, n, f) != 0) continue;
        size_t j = i + n;
        while (j < s.size() && std::isspace((unsigned char)s[j])) ++j;
        if (j >= s.size() || s[j] != '(' || IsIdent(s[i + n])) continue;
        // Collect arguments.
        int d = 0;
        size_t k = j;
        std::vector<std::string> args;
        std::string cur;
        for (; k < s.size(); ++k) {
          char c = s[k];
          if (c == '(') {
            if (d++ == 0) continue;
          } else if (c == ')') {
            if (--d == 0) break;
          } else if (c == ',' && d == 1) {
            args.push_back(Trim(cur));
            cur.clear();
            continue;
          }
          cur += c;
        }
        args.push_back(Trim(cur));
        for (auto& a : args) a = RewriteTexFetch(a, samplers, ctx);
        std::string fn = f;
        std::string smp = args.empty() ? "" : args[0];
        auto sit = samplers.find(smp);
        if (sit == samplers.end()) {
          ctx.warnings.push_back("texture fetch on unknown sampler '" + smp + "'");
          samplers[smp].name = smp;
          sit = samplers.find(smp);
        }
        std::string dim = fn.find("CUBE") != std::string::npos ? "CUBE"
                          : fn.find("3D") != std::string::npos ? "3D"
                          : fn.find("1D") != std::string::npos ? "1D" : "2D";
        sit->second.dim = dim;
        std::string T = smp + "_t", S = smp + "_s";
        std::string swz = dim == "1D" ? ".x" : dim == "2D" ? ".xy" : ".xyz";
        std::string a1 = args.size() > 1 ? args[1] : "0";
        std::string r;
        if (fn.find("lod") != std::string::npos)
          r = T + ".SampleLevel(" + S + ", (" + a1 + ")" + swz + ", (" + a1 + ").w)";
        else if (fn.find("bias") != std::string::npos)
          r = T + ".SampleBias(" + S + ", (" + a1 + ")" + swz + ", (" + a1 + ").w)";
        else if (fn.find("proj") != std::string::npos)
          r = T + ".Sample(" + S + ", (" + a1 + ")" + swz + " / (" + a1 + ").w)";
        else if (fn.find("grad") != std::string::npos || args.size() == 4)
          r = T + ".SampleGrad(" + S + ", " + a1 + ", " + args[2] + ", " + args[3] + ")";
        else
          r = T + ".Sample(" + S + ", " + a1 + ")";
        o += r;
        i = k + 1;
        matched = true;
        break;
      }
    }
    if (!matched) o += s[i++];
  }
  return o;
}

std::string MapSemantic(const std::string& sem, bool vs_output, bool ps_input, bool ps_output) {
  std::string u = Lower(Trim(sem));
  if (ps_output) {
    if (u.rfind("color", 0) == 0) return "SV_Target" + (u.size() > 5 ? u.substr(5) : std::string("0"));
    if (u == "depth" || u == "depth0") return "SV_Depth";
  }
  if (vs_output || ps_input) {
    if (u == "position" || u == "position0" || u == "sv_position") return "SV_Position";
  }
  if (ps_input) {
    if (u == "vpos") return "SV_Position";
    if (u == "vface") return "SV_IsFrontFace";
  }
  if (vs_output && (u == "psize" || u == "psize0")) return "PSIZE_UNUSED";
  if (u == "fog") return "FOG";
  return Trim(sem);
}

struct EntryInfo {
  std::string name;
  std::string stage;  // vs / ps
  std::string in_struct, out_struct;
  std::vector<std::pair<std::string, std::string>> vs_inputs;  // semantic, type
};

// Builds the effect and writes the outputs.
struct Effect {
  Context ctx;
  std::string name;
  uint64_t hash = 0;
  std::vector<Item> items;
  std::map<std::string, std::string> defines;
  std::map<std::string, SamplerInfo> samplers;
  std::vector<std::string> sampler_order;
  std::set<std::string> texture_params;
  std::vector<Param> params;
  std::vector<Technique> techniques;
  std::map<std::string, std::string> function_text;  // entry name -> text
  int cbuffer_size = 0;
};

void ParseSampler(Effect& fx, const std::string& text) {
  // [shared] sampler2D Name [: register(sN)] [= sampler_state { ... }];
  std::string head = text.substr(0, text.find_first_of("=;{"));
  std::string reg;
  auto colon = head.find(':');
  if (colon != std::string::npos) {
    reg = head.substr(colon + 1);
    head = head.substr(0, colon);
  }
  std::stringstream ss(head);
  std::vector<std::string> w;
  std::string x;
  while (ss >> x) w.push_back(x);
  if (w.size() < 2) return;
  SamplerInfo si;
  si.name = w.back();
  auto ann = si.name.find('<');
  if (ann != std::string::npos) si.name = si.name.substr(0, ann);
  std::string ty = Lower(w[w.size() - 2]);
  if (ty == "samplercube") si.dim = "CUBE";
  else if (ty == "sampler3d") si.dim = "3D";
  else if (ty == "sampler1d") si.dim = "1D";
  // register(s3): find an 's' immediately followed by a digit.
  for (size_t r = 0; r + 1 < reg.size(); ++r) {
    if ((reg[r] == 's' || reg[r] == 'S') && std::isdigit((unsigned char)reg[r + 1]) &&
        (r == 0 || !IsIdent(reg[r - 1]))) {
      si.slot = std::atoi(reg.c_str() + r + 1);
      break;
    }
  }
  if (text.find("sampler_state") != std::string::npos) {
    for (auto& [k, v] : ParseAssignments(BlockBody(text))) {
      std::string lk = Lower(k);
      if (lk == "texture") {
        std::string t = v;
        t.erase(std::remove_if(t.begin(), t.end(), [](char c) { return c == '(' || c == ')' || c == '<' || c == '>' || std::isspace((unsigned char)c); }), t.end());
        si.texture_param = t;
      } else {
        si.states[lk] = Lower(v);
      }
    }
  }
  if (si.texture_param.empty()) si.texture_param = si.name;
  if (!fx.samplers.count(si.name)) fx.sampler_order.push_back(si.name);
  fx.samplers[si.name] = si;
}

bool ParseGlobal(Effect& fx, const std::string& text, Param& out, bool& is_static) {
  std::string t = text;
  if (!t.empty() && t.back() == ';') t.pop_back();
  std::string init;
  // Annotations
  auto lt = t.find('<');
  auto eq = t.find('=');
  if (lt != std::string::npos && (eq == std::string::npos || lt < eq)) {
    auto gt = t.find('>', lt);
    if (gt != std::string::npos) t.erase(lt, gt - lt + 1);
    eq = t.find('=');
  }
  if (eq != std::string::npos) {
    init = Trim(t.substr(eq + 1));
    t = Trim(t.substr(0, eq));
  }
  auto colon = t.find(':');  // register/semantic on a global
  if (colon != std::string::npos) t = Trim(t.substr(0, colon));
  std::stringstream ss(t);
  std::vector<std::string> w;
  std::string x;
  while (ss >> x) w.push_back(x);
  is_static = false;
  bool shared = false;
  std::vector<std::string> rest;
  for (auto& s : w) {
    std::string l = Lower(s);
    if (l == "static") is_static = true;
    else if (l == "shared") shared = true;
    else if (l == "uniform" || l == "extern" || l == "const" || l == "volatile" || l == "row_major" || l == "column_major") continue;
    else rest.push_back(s);
  }
  if (rest.size() < 2) return false;
  std::string name = rest.back();
  std::string type = rest[rest.size() - 2];
  int arr = 0;
  auto br = name.find('[');
  if (br != std::string::npos) {
    std::string n = name.substr(br + 1);
    n = n.substr(0, n.find(']'));
    Eval e{fx.defines, n};
    arr = int(e.Expr());
    name = name.substr(0, br);
  }
  auto ty = ParseType(type);
  if (!ty) return false;
  out.name = name;
  out.decl_type = type;
  out.type = *ty;
  out.array = arr;
  out.shared = shared;
  if (!init.empty()) {
    Eval e{fx.defines, init};
    out.defaults = e.List();
    if (!e.ok) {
      fx.ctx.warnings.push_back("could not evaluate default of '" + name + "'");
      out.defaults.clear();
    }
  }
  return true;
}

// Rewrites a struct's semantics/types given how entry points use it.
std::string EmitStruct(const Struct& s, bool vs_in, bool vs_out, bool ps_in, bool ps_out) {
  std::string o = "struct " + s.name + "\n{\n";
  for (auto& m : s.members) {
    std::string type = m.decl_type;
    std::string interp = m.interp;
    bool integer = m.type.base == "int" || m.type.base == "uint" || m.type.base == "bool";
    if (integer && (vs_in || vs_out || ps_in)) {
      // Vertex data is converted to float on upload, and integer interstage
      // values need nointerpolation in SM4+.
      type = "float" + (m.type.cols > 1 ? std::to_string(m.type.cols) : std::string());
      if ((vs_out || ps_in) && interp.find("nointerpolation") == std::string::npos) interp += "nointerpolation ";
    }
    std::string sem = m.semantic.empty() ? "" : MapSemantic(m.semantic, vs_out, ps_in, ps_out);
    if ((vs_out || ps_in) && sem == "SV_Position" && interp.find("nointerpolation") != std::string::npos) {
      // never on position
    }
    o += "    " + interp + type + " " + m.name;
    if (m.array) o += "[" + std::to_string(m.array) + "]";
    if (!sem.empty() && (vs_in || vs_out || ps_in || ps_out)) o += " : " + sem;
    else if (!m.semantic.empty() && !(vs_in || vs_out || ps_in || ps_out)) o += " : " + m.semantic;
    o += ";\n";
  }
  o += "};\n";
  return o;
}

// Splits "VS_OUTPUT VS(const VS_INPUT input, out float4 x : COLOR)" into parts.
struct Signature {
  std::string ret, name, ret_sem;
  struct P { std::string mods, type, name, sem; };
  std::vector<P> params;
  size_t body_start = 0;
};

Signature ParseSignature(const std::string& fn) {
  Signature sig;
  size_t par = fn.find('(');
  size_t close = par;
  int d = 0;
  for (; close < fn.size(); ++close) {
    if (fn[close] == '(') ++d;
    if (fn[close] == ')' && --d == 0) break;
  }
  std::stringstream hs(fn.substr(0, par));
  std::vector<std::string> w;
  std::string x;
  while (hs >> x) w.push_back(x);
  if (!w.empty()) sig.name = w.back(), w.pop_back();
  for (auto& s : w) {
    std::string l = Lower(s);
    if (l == "inline" || l == "static") continue;
    sig.ret = s;
  }
  std::string plist = fn.substr(par + 1, close - par - 1);
  std::stringstream ps(plist);
  std::string p;
  while (std::getline(ps, p, ',')) {
    p = Trim(p);
    if (p.empty() || Lower(p) == "void") continue;
    Signature::P pp;
    auto c = p.find(':');
    if (c != std::string::npos) pp.sem = Trim(p.substr(c + 1)), p = Trim(p.substr(0, c));
    std::stringstream pw(p);
    std::vector<std::string> v;
    while (pw >> x) v.push_back(x);
    if (v.size() < 2) continue;
    pp.name = v.back(), v.pop_back();
    pp.type = v.back(), v.pop_back();
    for (auto& m : v) pp.mods += m + " ";
    sig.params.push_back(pp);
  }
  size_t brace = fn.find('{', close);
  std::string between = fn.substr(close + 1, brace - close - 1);
  auto c = between.find(':');
  if (c != std::string::npos) sig.ret_sem = Trim(between.substr(c + 1));
  sig.body_start = brace;
  return sig;
}

std::string EmitSignature(const Signature& s, bool is_vs, bool is_ps) {
  std::string o = s.ret + " " + s.name + "(";
  for (size_t i = 0; i < s.params.size(); ++i) {
    auto& p = s.params[i];
    std::string mods = p.mods;
    bool out = Lower(mods).find("out") != std::string::npos && Lower(mods).find("inout") == std::string::npos;
    std::string sem = p.sem;
    if (!sem.empty()) sem = MapSemantic(sem, is_vs && out, is_ps && !out, is_ps && out);
    std::string type = p.type;
    auto t = ParseType(type);
    if (t && !t->st && (t->base == "int" || t->base == "uint" || t->base == "bool") && !sem.empty() &&
        (is_vs || is_ps) && sem.rfind("SV_", 0) != 0) {
      type = "float" + (t->cols > 1 ? std::to_string(t->cols) : std::string());
      if ((is_vs && out) || (is_ps && !out)) mods += "nointerpolation ";
    }
    if (i) o += ", ";
    o += mods + type + " " + p.name;
    if (!sem.empty()) o += " : " + sem;
  }
  o += ")";
  if (!s.ret_sem.empty()) o += " : " + MapSemantic(s.ret_sem, is_vs, false, is_ps);
  return o;
}

bool Convert(Effect& fx, const fs::path& file, const fs::path& out_dir, const std::string& dxc,
             bool keep_half_pixel) {
  std::string raw = ReadFile(file);
  fx.hash = Fnv1a64(raw);
  fx.name = file.stem().string();
  std::string src = StripComments(ExpandIncludes(fx.ctx, file));
  fx.items = SplitTopLevel(src);

  // Pass 1: defines and structs.
  for (auto& it : fx.items) {
    if (it.kind == Item::kPreproc) {
      std::stringstream ss(it.text);
      std::string d, n;
      ss >> d >> n;
      if (d == "#define" && !n.empty() && n.find('(') == std::string::npos) {
        std::string v;
        std::getline(ss, v);
        fx.defines[n] = Trim(v);
      }
    } else if (it.kind == Item::kStruct && it.text.rfind("struct", 0) == 0) {
      std::stringstream ss(it.text);
      std::string kw, name;
      ss >> kw >> name;
      auto br = name.find('{');
      if (br != std::string::npos) name = name.substr(0, br);
      Struct s;
      s.name = name;
      // Expand array sizes that are macros before parsing.
      std::string body = BlockBody(it.text);
      for (auto& [k, v] : fx.defines) body = ReplaceWord(body, k, v);
      s.members = ParseMembers(body, fx.ctx);
      LayoutStruct(s);
      g_structs[name] = s;
    }
  }
  // Pass 2: samplers, textures, globals, techniques, functions.
  std::vector<std::string> statics;
  for (auto& it : fx.items) {
    switch (it.kind) {
      case Item::kSampler: ParseSampler(fx, it.text); break;
      case Item::kTexture: {
        std::string t = it.text;
        t = t.substr(0, t.find_first_of(";<=:"));
        std::stringstream ss(t);
        std::string w, last;
        while (ss >> w) last = w;
        fx.texture_params.insert(last);
        break;
      }
      case Item::kTechnique: fx.techniques.push_back(ParseTechnique(it.text)); break;
      case Item::kGlobal: {
        if (Trim(it.text) == ";") break;
        Param p;
        bool is_static = false;
        if (ParseGlobal(fx, it.text, p, is_static)) {
          if (is_static) {
            // keep as-is minus 'shared'
          } else {
            p.decl_line = it.text;
            fx.params.push_back(p);
          }
        } else {
          fx.ctx.warnings.push_back("unparsed global: " + it.text.substr(0, 80));
        }
        break;
      }
      case Item::kFunction: {
        Signature s = ParseSignature(it.text);
        fx.function_text[s.name] = it.text;
        break;
      }
      default: break;
    }
  }

  // Layout the constant buffer: every top-level parameter starts on a new
  // 16-byte register, matching how D3D9 effects assigned c# registers.
  int reg = 0;
  for (auto& p : fx.params) {
    p.offset = reg * 16;
    p.size = TotalSize(p.type, p.array);
    reg += AlignUp(p.size, 16) / 16;
  }
  fx.cbuffer_size = reg * 16;

  // Assign sampler slots: keep explicit registers, fill the rest.
  std::set<int> used;
  for (auto& n : fx.sampler_order)
    if (fx.samplers[n].slot >= 0) used.insert(fx.samplers[n].slot);
  int next = 0;
  for (auto& n : fx.sampler_order) {
    auto& s = fx.samplers[n];
    if (s.slot >= 0) continue;
    while (used.count(next)) ++next;
    s.slot = next;
    used.insert(next);
  }

  // Figure out how structs are used by entry points.
  std::set<std::string> vs_entries, ps_entries;
  for (auto& t : fx.techniques)
    for (auto& p : t.passes) {
      if (!p.vs.empty()) vs_entries.insert(p.vs);
      if (!p.ps.empty()) ps_entries.insert(p.ps);
    }
  std::set<std::string> s_vs_in, s_vs_out, s_ps_in, s_ps_out;
  std::map<std::string, EntryInfo> entries;
  auto note = [&](const std::string& fn, bool vs) {
    auto it = fx.function_text.find(fn);
    if (it == fx.function_text.end()) {
      fx.ctx.warnings.push_back("entry point not found: " + fn);
      return;
    }
    Signature s = ParseSignature(it->second);
    EntryInfo e;
    e.name = fn;
    e.stage = vs ? "vs" : "ps";
    if (g_structs.count(s.ret)) (vs ? s_vs_out : s_ps_out).insert(s.ret), e.out_struct = s.ret;
    for (auto& p : s.params) {
      bool out = Lower(p.mods).find("out") != std::string::npos && Lower(p.mods).find("inout") == std::string::npos;
      if (g_structs.count(p.type)) {
        if (out) (vs ? s_vs_out : s_ps_out).insert(p.type);
        else (vs ? s_vs_in : s_ps_in).insert(p.type), e.in_struct = p.type;
      }
      if (vs && !out) {
        if (g_structs.count(p.type)) {
          for (auto& m : g_structs[p.type].members) e.vs_inputs.emplace_back(m.semantic, m.decl_type);
        } else if (!p.sem.empty()) {
          e.vs_inputs.emplace_back(p.sem, p.type);
        }
      }
    }
    entries[fn + (vs ? "@vs" : "@ps")] = e;
  };
  for (auto& n : vs_entries) note(n, true);
  for (auto& n : ps_entries) note(n, false);
  for (auto& n : s_vs_in)
    if (s_vs_out.count(n) || s_ps_in.count(n))
      fx.ctx.warnings.push_back("struct " + n + " is both vertex input and interstage; semantics may be wrong");

  // ---- Emit modern HLSL.
  std::string h;
  h += "// Generated by fxconv from " + file.filename().string() + " (source hash " + Hex64(fx.hash) + ")\n";
  h += "// Do not edit: regenerated from the game's data at build time.\n\n";
  // Preprocessor + structs in original order.
  for (auto& it : fx.items) {
    if (it.kind == Item::kPreproc) {
      if (it.text.rfind("#include", 0) == 0) continue;
      h += it.text + "\n";
    } else if (it.kind == Item::kStruct) {
      std::stringstream ss(it.text);
      std::string kw, name;
      ss >> kw >> name;
      auto br = name.find('{');
      if (br != std::string::npos) name = name.substr(0, br);
      if (kw == "struct" && g_structs.count(name)) {
        h += EmitStruct(g_structs[name], s_vs_in.count(name) > 0, s_vs_out.count(name) > 0,
                        s_ps_in.count(name) > 0, s_ps_out.count(name) > 0);
      } else {
        h += it.text + "\n";
      }
    }
  }
  // Constant buffer.
  h += "\n[[vk::binding(0, 0)]] cbuffer NPEffectParams : register(b0, space0)\n{\n";
  if (fx.params.empty()) h += "    float4 np_unused_;\n";
  for (auto& p : fx.params) {
    std::string type = p.decl_type;
    if (Lower(type) == "matrix") type = "float4x4";
    h += "    " + type + " " + p.name;
    if (p.array) h += "[" + std::to_string(p.array) + "]";
    h += " : packoffset(c" + std::to_string(p.offset / 16) + ");\n";
  }
  h += "};\n\n";
  // Textures and samplers.
  for (auto& n : fx.sampler_order) {
    auto& s = fx.samplers[n];
    std::string tt = s.dim == "CUBE" ? "TextureCube" : ("Texture" + s.dim);
    h += "[[vk::binding(" + std::to_string(16 + s.slot) + ", 0)]] " + tt + " " + s.name +
         "_t : register(t" + std::to_string(16 + s.slot) + ", space0);\n";
    h += "[[vk::binding(" + std::to_string(32 + s.slot) + ", 0)]] SamplerState " + s.name +
         "_s : register(s" + std::to_string(32 + s.slot) + ", space0);\n";
  }
  h += "\n";
  // Statics and functions in original order.
  for (auto& it : fx.items) {
    if (it.kind == Item::kGlobal) {
      Param p;
      bool is_static = false;
      if (ParseGlobal(fx, it.text, p, is_static) && is_static) {
        h += ReplaceWord(it.text, "shared", "") + "\n";
      }
    } else if (it.kind == Item::kFunction) {
      Signature s = ParseSignature(it.text);
      std::string body = it.text.substr(s.body_start);
      bool is_vs = vs_entries.count(s.name) > 0, is_ps = ps_entries.count(s.name) > 0;
      if (!keep_half_pixel && s.name == "HalfPixelOffset") {
        // D3D10+ and Vulkan sample pixel centers at .5; the D3D9-era offset
        // would shift everything by half a pixel.
        body = "{\n}\n";
      }
      body = RewriteTexFetch(body, fx.samplers, fx.ctx);
      if (is_vs && is_ps) fx.ctx.warnings.push_back("function used as both VS and PS: " + s.name);
      h += EmitSignature(s, is_vs, is_ps) + "\n" + body + "\n\n";
    }
  }

  fs::create_directories(out_dir);
  fs::path hlsl_path = out_dir / (fx.name + ".hlsl");
  WriteFile(hlsl_path, h);

  // ---- Compile.
  bool ok = true;
  auto compile = [&](const EntryInfo& e) {
    std::string profile = e.stage + "_6_0";
    std::string base = (out_dir / (fx.name + "." + e.name + "." + e.stage)).string();
    std::string common = "\"" + dxc + "\" -nologo -HV 2021 -Zpr -O3 -Wno-ignored-attributes -T " + profile +
                         " -E " + e.name + " \"" + hlsl_path.string() + "\"";
    std::string c1 = common + " -Fo \"" + base + ".dxil\"";
    std::string c2 = common + " -spirv -fspv-target-env=vulkan1.1 -fvk-use-dx-layout" +
                     std::string(e.stage == "vs" ? " -fvk-invert-y" : "") + " -Fo \"" + base + ".spv\"";
#ifdef _WIN32
    // cmd.exe needs the whole line quoted when it starts with a quote.
    c1 = "\"" + c1 + "\"";
    c2 = "\"" + c2 + "\"";
#endif
    if (std::system(c1.c_str()) != 0) {
      fx.ctx.warnings.push_back("DXIL compile failed: " + e.name);
      ok = false;
    }
    if (std::system(c2.c_str()) != 0) {
      fx.ctx.warnings.push_back("SPIR-V compile failed: " + e.name);
      ok = false;
    }
  };
  if (!dxc.empty())
    for (auto& [k, e] : entries) compile(e);

  // ---- JSON metadata.
  std::string j = "{\n";
  j += "  \"name\": \"" + JsonEscape(fx.name) + "\",\n";
  j += "  \"source_file\": \"" + JsonEscape(file.filename().string()) + "\",\n";
  j += "  \"source_hash\": \"" + Hex64(fx.hash) + "\",\n";
  j += "  \"source_size\": " + std::to_string(raw.size()) + ",\n";
  j += "  \"cbuffer_size\": " + std::to_string(fx.cbuffer_size) + ",\n";
  j += "  \"params\": [\n";
  for (size_t i = 0; i < fx.params.size(); ++i) {
    auto& p = fx.params[i];
    std::string cls = p.type.st ? "struct" : p.type.is_matrix ? "matrix" : (p.type.cols > 1 ? "vector" : "scalar");
    j += "    {\"name\": \"" + p.name + "\", \"type\": \"" + p.type.base + "\", \"class\": \"" + cls +
         "\", \"rows\": " + std::to_string(p.type.rows) + ", \"cols\": " + std::to_string(p.type.cols) +
         ", \"elements\": " + std::to_string(p.array) + ", \"offset\": " + std::to_string(p.offset) +
         ", \"size\": " + std::to_string(p.size) + ", \"shared\": " + (p.shared ? "true" : "false");
    if (p.type.st) {
      j += ", \"struct_size\": " + std::to_string(p.type.st->size) + ", \"members\": [";
      int cur = 0;
      bool first = true;
      for (auto& m : p.type.st->members) {
        int size = TotalSize(m.type, m.array);
        if (NeedsRegisterStart(m.type, m.array)) cur = AlignUp(cur, 16);
        else if ((cur % 16) + size > 16) cur = AlignUp(cur, 16);
        if (!first) j += ", ";
        first = false;
        j += "{\"name\": \"" + m.name + "\", \"type\": \"" + m.type.base + "\", \"rows\": " +
             std::to_string(m.type.rows) + ", \"cols\": " + std::to_string(m.type.cols) + ", \"offset\": " +
             std::to_string(cur) + ", \"size\": " + std::to_string(size) + "}";
        cur += size;
        if (NeedsRegisterStart(m.type, m.array)) cur = AlignUp(cur, 16);
      }
      j += "]";
    }
    j += ", \"default\": [";
    for (size_t k = 0; k < p.defaults.size(); ++k) {
      char b[64];
      std::snprintf(b, sizeof(b), "%.9g", p.defaults[k]);
      j += (k ? ", " : "") + std::string(b);
    }
    j += "]}" + std::string(i + 1 < fx.params.size() ? "," : "") + "\n";
  }
  j += "  ],\n  \"samplers\": [\n";
  for (size_t i = 0; i < fx.sampler_order.size(); ++i) {
    auto& s = fx.samplers[fx.sampler_order[i]];
    j += "    {\"name\": \"" + s.name + "\", \"texture\": \"" + s.texture_param + "\", \"dim\": \"" + s.dim +
         "\", \"slot\": " + std::to_string(s.slot) + ", \"states\": {";
    bool first = true;
    for (auto& [k, v] : s.states) {
      j += std::string(first ? "" : ", ") + "\"" + k + "\": \"" + JsonEscape(v) + "\"";
      first = false;
    }
    j += "}}" + std::string(i + 1 < fx.sampler_order.size() ? "," : "") + "\n";
  }
  j += "  ],\n  \"entries\": [\n";
  {
    size_t i = 0;
    for (auto& [k, e] : entries) {
      j += "    {\"name\": \"" + e.name + "\", \"stage\": \"" + e.stage + "\", \"dxil\": \"" + fx.name + "." +
           e.name + "." + e.stage + ".dxil\", \"spirv\": \"" + fx.name + "." + e.name + "." + e.stage +
           ".spv\", \"inputs\": [";
      for (size_t q = 0; q < e.vs_inputs.size(); ++q)
        j += std::string(q ? ", " : "") + "{\"semantic\": \"" + e.vs_inputs[q].first + "\", \"type\": \"" +
             e.vs_inputs[q].second + "\", \"location\": " + std::to_string(q) + "}";
      j += "]}" + std::string(++i < entries.size() ? "," : "") + "\n";
    }
  }
  j += "  ],\n  \"techniques\": [\n";
  for (size_t i = 0; i < fx.techniques.size(); ++i) {
    auto& t = fx.techniques[i];
    j += "    {\"name\": \"" + t.name + "\", \"passes\": [\n";
    for (size_t q = 0; q < t.passes.size(); ++q) {
      auto& p = t.passes[q];
      j += "      {\"name\": \"" + p.name + "\", \"vs\": \"" + p.vs + "\", \"ps\": \"" + p.ps + "\", \"states\": {";
      for (size_t r = 0; r < p.states.size(); ++r)
        j += std::string(r ? ", " : "") + "\"" + Lower(p.states[r].first) + "\": \"" + JsonEscape(Lower(p.states[r].second)) + "\"";
      j += "}}" + std::string(q + 1 < t.passes.size() ? "," : "") + "\n";
    }
    j += "    ]}" + std::string(i + 1 < fx.techniques.size() ? "," : "") + "\n";
  }
  j += "  ],\n  \"warnings\": [";
  for (size_t i = 0; i < fx.ctx.warnings.size(); ++i)
    j += std::string(i ? ", " : "") + "\"" + JsonEscape(fx.ctx.warnings[i]) + "\"";
  j += "]\n}\n";
  WriteFile(out_dir / (fx.name + ".json"), j);
  for (auto& w : fx.ctx.warnings) std::fprintf(stderr, "fxconv: %s: warning: %s\n", fx.name.c_str(), w.c_str());
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  fs::path data, out;
  std::string dxc;
  bool keep_half_pixel = false;
  std::vector<fs::path> inputs;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--data" && i + 1 < argc) data = argv[++i];
    else if (a == "--out" && i + 1 < argc) out = argv[++i];
    else if (a == "--dxc" && i + 1 < argc) dxc = argv[++i];
    else if (a == "--keep-half-pixel") keep_half_pixel = true;
    else if (a == "--all" && i + 1 < argc) {
      fs::path dir = argv[++i];
      if (fs::is_directory(dir))
        for (auto& e : fs::directory_iterator(dir))
          if (Lower(e.path().extension().string()) == ".fx") inputs.push_back(e.path());
    } else inputs.push_back(a);
  }
  if (out.empty() || inputs.empty()) {
    std::fprintf(stderr, "usage: fxconv --data <root> --out <dir> [--dxc <dxc>] (--all <dir> | file.fx...)\n");
    return 2;
  }
  std::sort(inputs.begin(), inputs.end());
  int failures = 0;
  std::string index = "{\n  \"effects\": [\n";
  for (size_t i = 0; i < inputs.size(); ++i) {
    g_structs.clear();
    Effect fx;
    fx.ctx.data_root = data;
    bool ok = Convert(fx, inputs[i], out, dxc, keep_half_pixel);
    if (!ok) ++failures;
    std::printf("fxconv: %-28s %s  (%zu params, %zu samplers, %zu techniques)\n",
                inputs[i].filename().string().c_str(), ok ? "ok" : "FAILED", fx.params.size(),
                fx.samplers.size(), fx.techniques.size());
    index += "    {\"name\": \"" + fx.name + "\", \"source_hash\": \"" + Hex64(fx.hash) + "\", \"ok\": " +
             (ok ? "true" : "false") + "}" + (i + 1 < inputs.size() ? "," : "") + "\n";
  }
  index += "  ]\n}\n";
  WriteFile(out / "index.json", index);
  return failures ? 1 : 0;
}
