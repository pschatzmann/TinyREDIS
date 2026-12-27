#pragma once
#include <ctype.h>
#include <math.h>
#include <stdio.h>

#include "RedisConfig.h"

namespace tinyredis {

/// Conversion and matching functions. We do not use printf for 64 bit integers
/// because it is not supported by the newlib-nano of many microcontrollers.
/// @ingroup redis_internal
struct RedisUtil {
  /// Buffer size which is big enough for formatInt() and formatDouble()
  static constexpr size_t kNumberSize = 40;
  /// Buffer size which is big enough for formatDouble() with plain = true
  static constexpr size_t kPlainSize = 360;

  /// Writes the number and provides the length
  static size_t formatInt(int64_t value, char* out) {
    char tmp[20];
    size_t n = 0, len = 0;
    uint64_t v = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    do {
      tmp[n++] = '0' + (char)(v % 10);
      v /= 10;
    } while (v != 0);
    if (value < 0) out[len++] = '-';
    while (n > 0) out[len++] = tmp[--n];
    out[len] = 0;
    return len;
  }

  /// Strict integer conversion like in Redis: no blanks, no + and no leading 0
  static bool parseInt(const char* s, size_t len, int64_t& result) {
    if (len == 0 || len > 20) return false;
    if (len == 1 && s[0] == '0') {
      result = 0;
      return true;
    }
    bool negative = s[0] == '-';
    size_t pos = negative ? 1 : 0;
    if (pos == len || s[pos] < '1' || s[pos] > '9') return false;
    const uint64_t limit = (uint64_t)INT64_MAX + (negative ? 1 : 0);
    uint64_t v = 0;
    for (; pos < len; pos++) {
      if (s[pos] < '0' || s[pos] > '9') return false;
      uint64_t digit = s[pos] - '0';
      if (v > (limit - digit) / 10) return false;
      v = v * 10 + digit;
    }
    result = negative ? (int64_t)(0 - v) : (int64_t)v;
    return true;
  }

  /// Converts a 0 terminated string of the indicated length
  static bool parseDouble(const char* s, size_t len, double& result) {
    if (len == 0 || isspace((unsigned char)s[0])) return false;
    char* end = nullptr;
    result = strtod(s, &end);
    return end == s + len && !isnan(result);
  }

  /// Shortest representation which provides the same number, in the same format
  /// as the official server.
  /// @param value the number to convert
  /// @param out buffer with at least kNumberSize or (if plain) kPlainSize bytes
  /// @param plain never use an exponent and hide rounding errors: this is the
  /// format of INCRBYFLOAT
  static size_t formatDouble(double value, char* out, bool plain = false) {
    return formatReal(value, out, plain, plain ? 15 : 17, false);
  }

  /// Shortest representation of a float: 0.1f is 0.1 and not 0.10000000149
  static size_t formatFloat(float value, char* out) {
    return formatReal(value, out, false, 9, true);
  }

  /// Compares with a text ignoring the case
  template <typename S>
  static bool equals(const S& a, const char* b) {
    return a.size() == strlen(b) && strncasecmp(a.data(), b, a.size()) == 0;
  }

  /// Glob-style pattern matching: supports * ? [a-z] [^a] and \ as escape
  static bool match(const char* p, size_t plen, const char* s, size_t slen) {
    // Iterative: we only need to go back to the last *
    size_t pi = 0, si = 0, starP = (size_t)-1, starS = 0;
    while (si < slen) {
      size_t next = pi;
      if (pi < plen && p[pi] == '*') {
        starP = pi++;
        starS = si;
        continue;
      }
      if (pi < plen && matchOne(p, plen, next, s[si])) {
        pi = next;
        si++;
        continue;
      }
      if (starP == (size_t)-1) return false;
      pi = starP + 1;
      si = ++starS;
    }
    while (pi < plen && p[pi] == '*') pi++;
    return pi == plen;
  }

  template <typename S1, typename S2>
  static bool match(const S1& pattern, const S2& text) {
    return match(pattern.data(), pattern.size(), text.data(), text.size());
  }

 protected:
  /// Matches one character and moves pos behind the pattern element
  static bool matchOne(const char* p, size_t plen, size_t& pos, char c) {
    char pc = p[pos];
    if (pc == '?') {
      pos++;
      return true;
    }
    if (pc == '\\' && pos + 1 < plen) {
      pos += 2;
      return p[pos - 1] == c;
    }
    if (pc != '[') {
      pos++;
      return pc == c;
    }
    pos++;
    bool negate = pos < plen && p[pos] == '^';
    if (negate) pos++;
    bool found = false;
    while (pos < plen && p[pos] != ']') {
      if (p[pos] == '\\' && pos + 1 < plen) {
        pos++;
        if (p[pos] == c) found = true;
      } else if (pos + 2 < plen && p[pos + 1] == '-') {
        unsigned char lo = p[pos], hi = p[pos + 2], uc = c;
        if (lo > hi) {
          unsigned char tmp = lo;
          lo = hi;
          hi = tmp;
        }
        if (uc >= lo && uc <= hi) found = true;
        pos += 2;
      } else if (p[pos] == c) {
        found = true;
      }
      pos++;
    }
    if (pos < plen) pos++;  // closing bracket
    return found != negate;
  }

  static size_t copy(const char* text, char* out) {
    strcpy(out, text);
    return strlen(text);
  }

  static size_t formatReal(double value, char* out, bool plain, int maxDigits,
                           bool isFloat) {
    if (isnan(value)) return copy("nan", out);
    if (isinf(value)) return copy(value > 0 ? "inf" : "-inf", out);
    // integers are the most common case: the limit is 2^62
    if (fabs(value) < 4611686018427387904.0 &&
        value == (double)(int64_t)value) {
      return formatInt((int64_t)value, out);
    }
    // find the min number of digits: d.ddde[+-]xx
    char tmp[kNumberSize];
    for (int digits = 1; digits <= maxDigits; digits++) {
      // newlib-nano might not support floating point numbers
      int len = snprintf(tmp, sizeof(tmp), "%.*e", digits - 1, value);
      if (len < 5) formatExponent(value, digits, tmp);
      double back = strtod(tmp, nullptr);
      if (isFloat ? (float)back == (float)value : back == value) break;
    }
    char num[20];
    int n = 0;
    const char* p = tmp;
    for (; *p && *p != 'e'; p++) {
      if (*p >= '0' && *p <= '9' && n < (int)sizeof(num)) num[n++] = *p;
    }
    int exponent = *p == 'e' ? atoi(p + 1) : 0;
    while (n > 1 && num[n - 1] == '0') n--;
    return emit(num, n, exponent, value < 0, plain, out);
  }

  /// Same rules as fpconv_dtoa which is used by the official server
  static size_t emit(const char* num, int n, int exponent, bool negative,
                     bool plain, char* out) {
    size_t len = 0;
    if (negative) out[len++] = '-';
    int k = exponent - n + 1;  // value = num * 10^k
    int absExp = exponent < 0 ? -exponent : exponent;
    if (k >= 0 && (plain || absExp < n + 7)) {
      for (int j = 0; j < n; j++) out[len++] = num[j];
      for (int j = 0; j < k; j++) out[len++] = '0';
    } else if (k < 0 && (plain || k > -7 || absExp < 4)) {
      int point = n + k;  // number of digits before the point
      if (point <= 0) {
        out[len++] = '0';
        out[len++] = '.';
        for (int j = point; j < 0; j++) out[len++] = '0';
        for (int j = 0; j < n; j++) out[len++] = num[j];
      } else {
        for (int j = 0; j < n; j++) {
          if (j == point) out[len++] = '.';
          out[len++] = num[j];
        }
      }
    } else {
      out[len++] = num[0];
      if (n > 1) {
        out[len++] = '.';
        for (int j = 1; j < n; j++) out[len++] = num[j];
      }
      out[len++] = 'e';
      out[len++] = exponent < 0 ? '-' : '+';
      len += formatInt(absExp, out + len);
    }
    out[len] = 0;
    return len;
  }

  /// Same result as printf("%.*e"): for microcontrollers which do not support
  /// floating point numbers in printf. Values with 16 or more digits might have
  /// a rounding error in the last digit.
  static void formatExponent(double value, int digits, char* out) {
    double v = fabs(value);
    int exponent = (int)floor(log10(v));
    int shift = digits - 1 - exponent;
    // in 2 steps, because 10^shift might exceed the range of a double
    int half = shift / 2;
    int64_t number =
        (int64_t)(v * pow(10, half) * pow(10, shift - half) + 0.5);
    char tmp[kNumberSize];
    int len = (int)formatInt(number, tmp);
    // e.g. 9.99 has been rounded to 10.0 or log10() was not exact
    exponent += len - digits;
    if (value < 0) *out++ = '-';
    *out++ = tmp[0];
    *out++ = '.';
    for (int j = 1; j < len; j++) *out++ = tmp[j];
    *out++ = 'e';
    formatInt(exponent, out);
  }
};

}  // namespace tinyredis
