#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dt {

class JsonError : public std::runtime_error {
 public:
  JsonError(const std::string& message, int line) : std::runtime_error(message), line_(line) {}
  int line() const { return line_; }

 private:
  int line_;
};

// Accessors throw JsonError naming the file, line and key when the value is missing or has another type.
class Json {
 public:
  bool is_null() const { return type_ == Type::null; }
  double number() const;
  bool boolean() const;
  const std::string& string() const;

  bool has(std::string_view key) const;
  const Json& operator[](std::string_view key) const;
  double number_or(std::string_view key, double fallback) const;

  size_t size() const;
  const Json& operator[](size_t index) const;
  const Json& operator[](int index) const { return (*this)[static_cast<size_t>(index)]; }

  // Object members in file order.
  const std::vector<std::pair<std::string, Json>>& members() const;

 private:
  friend class JsonParser;
  enum class Type { null, boolean, number, string, array, object };

  const Json* find(std::string_view key) const;
  void expect(Type type) const;
  [[noreturn]] void fail(const std::string& path, const std::string& problem) const;

  Type type_ = Type::null;
  bool boolean_ = false;
  double number_ = 0;
  std::string string_;
  std::vector<Json> items_;
  std::vector<std::pair<std::string, Json>> members_;
  std::string path_;
  std::shared_ptr<const std::string> source_;
  int line_ = 0;
};

// `source` is the file name used in error messages.
Json parse_json(std::string_view text, std::string_view source = "");
Json load_json_file(const std::string& path);

}  // namespace dt
