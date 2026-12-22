// Minimal JSON reader for the fxconv effect descriptions.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nplus::json {

struct Value {
  enum class Type { kNull, kBool, kNumber, kString, kArray, kObject } type = Type::kNull;
  bool b = false;
  double n = 0.0;
  std::string s;
  std::vector<Value> a;
  std::map<std::string, Value> o;

  const Value& operator[](const std::string& key) const;
  const Value& operator[](size_t i) const;
  size_t size() const { return type == Type::kArray ? a.size() : o.size(); }
  bool has(const std::string& key) const { return o.count(key) != 0; }
  std::string str(const std::string& fallback = {}) const { return type == Type::kString ? s : fallback; }
  double num(double fallback = 0.0) const { return type == Type::kNumber ? n : fallback; }
  int integer(int fallback = 0) const { return type == Type::kNumber ? int(n) : fallback; }
  bool boolean(bool fallback = false) const { return type == Type::kBool ? b : fallback; }
};

// Returns false and sets error on malformed input.
bool Parse(std::string_view text, Value& out, std::string* error = nullptr);

}  // namespace nplus::json
