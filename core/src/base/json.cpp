#include "base/json.h"

#include <xlocale.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace dt {

namespace {

constexpr int kMaxDepth = 100;

std::string describe(const std::string& source, int line, const std::string& problem) {
  return (source.empty() ? "line " : source + ":") + std::to_string(line) + ": " + problem;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

}  // namespace

class JsonParser {
 public:
  JsonParser(std::string_view text, std::string_view source)
      : text_(text), source_(std::make_shared<const std::string>(source)) {}

  Json parse_document() {
    Json value = parse_value("", 0);
    skip_space();
    if (position_ != text_.size()) fail("unexpected text after the end");
    return value;
  }

 private:
  [[noreturn]] void fail(const std::string& problem) const {
    throw JsonError(describe(*source_, line_, problem), line_);
  }

  char peek() const { return position_ < text_.size() ? text_[position_] : '\0'; }

  void skip_space() {
    while (position_ < text_.size()) {
      const char c = text_[position_];
      if (c == '\n') ++line_;
      else if (c != ' ' && c != '\t' && c != '\r') return;
      ++position_;
    }
  }

  bool accept(char c) {
    skip_space();
    if (peek() != c) return false;
    ++position_;
    return true;
  }

  void require(char c) {
    if (accept(c)) return;
    if (position_ == text_.size()) fail(std::string("file ends where '") + c + "' was expected");
    fail(std::string("expected '") + c + "' instead of '" + peek() + "'");
  }

  bool accept_word(std::string_view word) {
    if (text_.substr(position_, word.size()) != word) return false;
    position_ += word.size();
    return true;
  }

  Json parse_value(const std::string& path, int depth) {
    if (depth > kMaxDepth) fail("nested too deeply");
    skip_space();
    Json value;
    value.path_ = path;
    value.source_ = source_;
    value.line_ = line_;
    const char c = peek();
    if (c == '{') {
      parse_object(value, depth);
    } else if (c == '[') {
      parse_array(value, depth);
    } else if (c == '"') {
      value.type_ = Json::Type::string;
      value.string_ = parse_string();
    } else if (c == '-' || is_digit(c)) {
      value.type_ = Json::Type::number;
      value.number_ = parse_number();
    } else if (accept_word("true")) {
      value.type_ = Json::Type::boolean;
      value.boolean_ = true;
    } else if (accept_word("false")) {
      value.type_ = Json::Type::boolean;
    } else if (!accept_word("null")) {
      fail(path.empty() ? "expected a value" : path + ": expected a value");
    }
    return value;
  }

  void parse_object(Json& object, int depth) {
    object.type_ = Json::Type::object;
    require('{');
    if (accept('}')) return;
    do {
      skip_space();
      if (peek() != '"') fail("expected a key in quotes");
      std::string key = parse_string();
      if (object.find(key)) fail("key " + key + " appears twice");
      require(':');
      Json value = parse_value(object.path_.empty() ? key : object.path_ + "." + key, depth + 1);
      object.members_.emplace_back(std::move(key), std::move(value));
    } while (accept(','));
    require('}');
  }

  void parse_array(Json& array, int depth) {
    array.type_ = Json::Type::array;
    require('[');
    if (accept(']')) return;
    do {
      array.items_.push_back(
          parse_value(array.path_ + "[" + std::to_string(array.items_.size()) + "]", depth + 1));
    } while (accept(','));
    require(']');
  }

  void skip_digits() {
    if (!is_digit(peek())) fail("malformed number");
    while (is_digit(peek())) ++position_;
  }

  double parse_number() {
    const size_t start = position_;
    if (peek() == '-') ++position_;
    if (peek() == '0') {
      ++position_;
      if (is_digit(peek())) fail("malformed number");
    } else {
      skip_digits();
    }
    if (peek() == '.') {
      ++position_;
      skip_digits();
    }
    if (peek() == 'e' || peek() == 'E') {
      ++position_;
      if (peek() == '+' || peek() == '-') ++position_;
      skip_digits();
    }
    const std::string digits(text_.substr(start, position_ - start));
    // A host may switch the global locale to a decimal comma; the null locale is always "C".
    const double value = strtod_l(digits.c_str(), nullptr, nullptr);
    if (!std::isfinite(value)) fail("number is too large");
    return value;
  }

  uint32_t parse_hex4() {
    uint32_t code = 0;
    for (int i = 0; i < 4; ++i, ++position_) {
      const char c = peek();
      code *= 16;
      if (is_digit(c)) code += static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') code += static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') code += static_cast<uint32_t>(c - 'A' + 10);
      else fail("malformed \\u escape");
    }
    return code;
  }

  void parse_unicode(std::string& out) {
    uint32_t code = parse_hex4();
    if (code >= 0xd800 && code < 0xe000) {
      if (code >= 0xdc00 || !accept_word("\\u")) fail("malformed \\u escape");
      const uint32_t low = parse_hex4();
      if (low < 0xdc00 || low > 0xdfff) fail("malformed \\u escape");
      code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
    }
    if (code < 0x80) {
      out += static_cast<char>(code);
      return;
    }
    const int extra = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
    static constexpr uint32_t kLead[] = {0, 0xc0, 0xe0, 0xf0};
    out += static_cast<char>(kLead[extra] | (code >> (6 * extra)));
    for (int i = extra - 1; i >= 0; --i) out += static_cast<char>(0x80 | ((code >> (6 * i)) & 0x3f));
  }

  std::string parse_string() {
    ++position_;
    std::string out;
    while (true) {
      if (position_ == text_.size()) fail("text is missing the closing quote");
      const char c = text_[position_++];
      if (c == '"') return out;
      if (static_cast<unsigned char>(c) < 0x20) fail("text is missing the closing quote");
      if (c != '\\') {
        out += c;
        continue;
      }
      const char escape = peek();
      ++position_;
      switch (escape) {
        case '"': case '\\': case '/': out += escape; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': parse_unicode(out); break;
        default: fail("unknown escape in text");
      }
    }
  }

  std::string_view text_;
  std::shared_ptr<const std::string> source_;
  size_t position_ = 0;
  int line_ = 1;
};

void Json::fail(const std::string& path, const std::string& problem) const {
  throw JsonError(describe(source_ ? *source_ : "", line_, (path.empty() ? "document" : path) + " " + problem),
                  line_);
}

void Json::expect(Type type) const {
  static constexpr const char* kNames[] = {"null", "true or false", "a number", "text", "a list", "an object"};
  if (type_ != type) fail(path_, std::string("must be ") + kNames[static_cast<int>(type)]);
}

double Json::number() const {
  expect(Type::number);
  return number_;
}

bool Json::boolean() const {
  expect(Type::boolean);
  return boolean_;
}

const std::string& Json::string() const {
  expect(Type::string);
  return string_;
}

const Json* Json::find(std::string_view key) const {
  const auto it = std::find_if(members_.begin(), members_.end(), [&](const auto& m) { return m.first == key; });
  return it == members_.end() ? nullptr : &it->second;
}

bool Json::has(std::string_view key) const {
  expect(Type::object);
  return find(key) != nullptr;
}

const Json& Json::operator[](std::string_view key) const {
  expect(Type::object);
  const Json* value = find(key);
  if (!value) fail((path_.empty() ? "" : path_ + ".") + std::string(key), "is missing");
  return *value;
}

double Json::number_or(std::string_view key, double fallback) const {
  return has(key) ? (*this)[key].number() : fallback;
}

size_t Json::size() const {
  if (type_ == Type::object) return members_.size();
  expect(Type::array);
  return items_.size();
}

const Json& Json::operator[](size_t index) const {
  expect(Type::array);
  if (index >= items_.size()) fail(path_ + "[" + std::to_string(index) + "]", "is missing");
  return items_[index];
}

const std::vector<std::pair<std::string, Json>>& Json::members() const {
  expect(Type::object);
  return members_;
}

Json parse_json(std::string_view text, std::string_view source) {
  return JsonParser(text, source).parse_document();
}

Json load_json_file(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  if (!file) throw std::runtime_error(path + ": cannot read the file");
  return parse_json(text, path);
}

}  // namespace dt
