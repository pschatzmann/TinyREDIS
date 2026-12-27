#pragma once
#include <string>
#include <vector>

#include "RedisUtil.h"

namespace tinyredis {

/// Reply of the server to a command
/// @ingroup redis_client
class RedisReply {
 public:
  enum class Type : uint8_t { Nil, Status, Error, Integer, Bulk, Array };

  RedisReply() = default;
  RedisReply(Type type, const std::string& text) : type_(type), text(text) {}

  Type type() const { return type_; }
  /// The value does not exist
  bool isNil() const { return type_ == Type::Nil; }
  /// The command has failed: str() provides the error message
  bool isError() const { return type_ == Type::Error; }
  bool isArray() const { return type_ == Type::Array; }
  /// True if there was no error
  explicit operator bool() const { return !isError(); }

  /// Text of a status, error, string or number. The value might contain any
  /// binary data
  const std::string& str() const { return text; }
  const char* c_str() const { return text.c_str(); }

  /// Provides the value as integer: the default is returned if this is not
  /// possible
  int64_t toInt(int64_t defaultValue = 0) const {
    int64_t result;
    if (isError()) return defaultValue;
    return RedisUtil::parseInt(text.data(), text.size(), result)
               ? result
               : defaultValue;
  }

  /// Provides the value as double: the default is returned if this is not
  /// possible
  double toDouble(double defaultValue = 0) const {
    double result;
    if (isError()) return defaultValue;
    return RedisUtil::parseDouble(text.c_str(), text.size(), result)
               ? result
               : defaultValue;
  }

  /// Number of array elements
  size_t size() const { return elements.size(); }
  /// Array element: provides nil if the index is not valid
  const RedisReply& operator[](size_t index) const {
    static const RedisReply nil;
    return index < elements.size() ? elements[index] : nil;
  }
  std::vector<RedisReply>::const_iterator begin() const {
    return elements.begin();
  }
  std::vector<RedisReply>::const_iterator end() const {
    return elements.end();
  }

 protected:
  friend class RedisClient;
  Type type_ = Type::Nil;
  std::string text;
  std::vector<RedisReply> elements;
};

}  // namespace tinyredis
