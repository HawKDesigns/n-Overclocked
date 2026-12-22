#include "fx/json.h"

#include <cctype>
#include <cstdlib>

namespace nplus::json {

namespace {

const Value kNull{};

struct Parser {
  std::string_view t;
  size_t p = 0;
  std::string err;

  void Ws() {
    while (p < t.size() && std::isspace(static_cast<unsigned char>(t[p]))) ++p;
  }
  bool Fail(const char* what) {
    if (err.empty()) err = std::string(what) + " at offset " + std::to_string(p);
    return false;
  }
  bool Str(std::string& out) {
    if (p >= t.size() || t[p] != '"') return Fail("expected string");
    ++p;
    while (p < t.size() && t[p] != '"') {
      char c = t[p++];
      if (c == '\\' && p < t.size()) {
        char e = t[p++];
        switch (e) {
          case 'n': out += '\n'; break;
          case 't': out += '\t'; break;
          case 'r': out += '\r'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case 'u': {
            if (p + 4 > t.size()) return Fail("bad escape");
            unsigned v = std::strtoul(std::string(t.substr(p, 4)).c_str(), nullptr, 16);
            p += 4;
            if (v < 0x80) out += char(v);
            else if (v < 0x800) out += char(0xC0 | (v >> 6)), out += char(0x80 | (v & 0x3F));
            else out += char(0xE0 | (v >> 12)), out += char(0x80 | ((v >> 6) & 0x3F)), out += char(0x80 | (v & 0x3F));
            break;
          }
          default: out += e;
        }
      } else {
        out += c;
      }
    }
    if (p >= t.size()) return Fail("unterminated string");
    ++p;
    return true;
  }
  bool Val(Value& v) {
    Ws();
    if (p >= t.size()) return Fail("unexpected end");
    char c = t[p];
    if (c == '{') {
      v.type = Value::Type::kObject;
      ++p;
      Ws();
      if (p < t.size() && t[p] == '}') return ++p, true;
      for (;;) {
        Ws();
        std::string k;
        if (!Str(k)) return false;
        Ws();
        if (p >= t.size() || t[p] != ':') return Fail("expected ':'");
        ++p;
        if (!Val(v.o[k])) return false;
        Ws();
        if (p < t.size() && t[p] == ',') { ++p; continue; }
        if (p < t.size() && t[p] == '}') return ++p, true;
        return Fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.type = Value::Type::kArray;
      ++p;
      Ws();
      if (p < t.size() && t[p] == ']') return ++p, true;
      for (;;) {
        v.a.emplace_back();
        if (!Val(v.a.back())) return false;
        Ws();
        if (p < t.size() && t[p] == ',') { ++p; continue; }
        if (p < t.size() && t[p] == ']') return ++p, true;
        return Fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.type = Value::Type::kString;
      return Str(v.s);
    }
    if (t.substr(p, 4) == "true") return v.type = Value::Type::kBool, v.b = true, p += 4, true;
    if (t.substr(p, 5) == "false") return v.type = Value::Type::kBool, v.b = false, p += 5, true;
    if (t.substr(p, 4) == "null") return v.type = Value::Type::kNull, p += 4, true;
    std::string num;
    while (p < t.size() && (std::isdigit(static_cast<unsigned char>(t[p])) || t[p] == '-' || t[p] == '+' ||
                            t[p] == '.' || t[p] == 'e' || t[p] == 'E'))
      num += t[p++];
    if (num.empty()) return Fail("unexpected character");
    v.type = Value::Type::kNumber;
    v.n = std::strtod(num.c_str(), nullptr);
    return true;
  }
};

}  // namespace

const Value& Value::operator[](const std::string& key) const {
  auto it = o.find(key);
  return it == o.end() ? kNull : it->second;
}

const Value& Value::operator[](size_t i) const { return i < a.size() ? a[i] : kNull; }

bool Parse(std::string_view text, Value& out, std::string* error) {
  Parser ps{text};
  out = Value{};
  bool ok = ps.Val(out);
  if (!ok && error) *error = ps.err;
  return ok;
}

}  // namespace nplus::json
