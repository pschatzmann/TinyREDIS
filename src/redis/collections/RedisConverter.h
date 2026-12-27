#pragma once
#include <limits>
#include <type_traits>

#include "../RedisClient.h"

namespace tinyredis {

/**
 * @brief Converts the elements of the collections to text and back. Numbers,
 * bool, String and std::string are supported: provide a specialization with the
 * same 2 methods for your own types. toRedis() can return a std::string.
 * @ingroup redis_collections
 */
template <typename T, typename Enable = void>
struct RedisConverter;

/// Integers and bool
/// @ingroup redis_collections
template <typename T>
struct RedisConverter<
    T, typename std::enable_if<std::is_integral<T>::value>::type> {
  static RedisArg toRedis(T value) { return RedisArg(value); }
  static bool fromRedis(const std::string& text, T& value) {
    int64_t number;
    if (!RedisUtil::parseInt(text.data(), text.size(), number)) return false;
    // the number must fit into the type
    if ((int64_t)(T)number != number) return false;
    if (std::is_unsigned<T>::value && sizeof(T) < 8 && number < 0) return false;
    value = (T)number;
    return true;
  }
};

/// float and double
/// @ingroup redis_collections
template <typename T>
struct RedisConverter<
    T, typename std::enable_if<std::is_floating_point<T>::value>::type> {
  static RedisArg toRedis(T value) { return RedisArg(value); }
  static bool fromRedis(const std::string& text, T& value) {
    double number;
    if (!RedisUtil::parseDouble(text.c_str(), text.size(), number)) return false;
    value = (T)number;
    return true;
  }
};

/// std::string: might contain any binary data
/// @ingroup redis_collections
template <>
struct RedisConverter<std::string> {
  static RedisArg toRedis(const std::string& value) { return RedisArg(value); }
  static bool fromRedis(const std::string& text, std::string& value) {
    value = text;
    return true;
  }
};

/// Arduino String
/// @ingroup redis_collections
template <>
struct RedisConverter<String> {
  static RedisArg toRedis(const String& value) { return RedisArg(value); }
  static bool fromRedis(const std::string& text, String& value) {
    value = text.c_str();
    return true;
  }
};

}  // namespace tinyredis
