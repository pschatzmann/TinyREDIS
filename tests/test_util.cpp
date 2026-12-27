// Tests for the conversions, the pattern matching and the protocol
#include "TestHarness.h"

static bool toInt(const char* text, int64_t& value) {
  return RedisUtil::parseInt(text, strlen(text), value);
}

static std::string intText(int64_t v) {
  char tmp[RedisUtil::kNumberSize];
  return std::string(tmp, RedisUtil::formatInt(v, tmp));
}

static std::string doubleText(double v, bool plain = false) {
  char tmp[RedisUtil::kPlainSize];
  return std::string(tmp, RedisUtil::formatDouble(v, tmp, plain));
}

static bool match(const char* pattern, const char* text) {
  return RedisUtil::match(pattern, strlen(pattern), text, strlen(text));
}

TEST_CASE(parse_int) {
  int64_t v = 0;
  CHECK(toInt("0", v) && v == 0);
  CHECK(toInt("-12", v) && v == -12);
  CHECK(toInt("9223372036854775807", v) && v == INT64_MAX);
  CHECK(toInt("-9223372036854775808", v) && v == INT64_MIN);
  for (const char* bad : {"", "-", "+1", " 1", "1 ", "01", "-0", "1.0", "a",
                          "9223372036854775808", "-9223372036854775809",
                          "99999999999999999999", "18446744073709551617"}) {
    CHECK(!toInt(bad, v));
  }
}

TEST_CASE(format_int) {
  CHECK_STR(intText(0), "0");
  CHECK_STR(intText(-120), "-120");
  CHECK_STR(intText(INT64_MAX), "9223372036854775807");
  CHECK_STR(intText(INT64_MIN), "-9223372036854775808");
}

TEST_CASE(parse_double) {
  double v;
  CHECK(RedisUtil::parseDouble("1.5", 3, v) && v == 1.5);
  CHECK(RedisUtil::parseDouble("-1e3", 4, v) && v == -1000);
  CHECK(RedisUtil::parseDouble("inf", 3, v) && isinf(v));
  CHECK(!RedisUtil::parseDouble("", 0, v));
  CHECK(!RedisUtil::parseDouble(" 1", 2, v));
  CHECK(!RedisUtil::parseDouble("1x", 2, v));
  CHECK(!RedisUtil::parseDouble("nan", 3, v));
  CHECK(!RedisUtil::parseDouble("1\0", 2, v));
}

TEST_CASE(format_double) {
  CHECK_STR(doubleText(3), "3");
  CHECK_STR(doubleText(0.1), "0.1");
  CHECK_STR(doubleText(-21.75), "-21.75");
  CHECK_STR(doubleText(0.1 + 0.2), "0.30000000000000004");
  CHECK_STR(doubleText(0.1 + 0.2, true), "0.3");
  CHECK_STR(doubleText(1e300), "1e+300");
  CHECK_STR(doubleText(1.5e-10), "1.5e-10");
  CHECK_STR(doubleText(1.5e-10, true), "0.00000000015");
  CHECK_STR(doubleText(INFINITY), "inf");
  CHECK_STR(doubleText(-INFINITY), "-inf");
  CHECK(doubleText(-1.7976931348623157e308, true).size() == 310);
  for (double v : {1.0 / 3, 2.0 / 3 * 1e20, 1.7976931348623157e308,
                   5e-324, 123456789.123456789, 4503599627370497.5}) {
    CHECK(strtod(doubleText(v).c_str(), nullptr) == v);
  }
}

/// Access to the internals
struct TestUtil : public RedisUtil {
  /// Shortest digits without printf
  static std::string shortest(double v) {
    char tmp[kNumberSize];
    for (int digits = 1; digits <= 17; digits++) {
      formatExponent(v, digits, tmp);
      if (strtod(tmp, nullptr) == v) break;
    }
    return tmp;
  }
};

TEST_CASE(format_double_without_printf) {
  CHECK_STR(TestUtil::shortest(21.75), "2.175e1");
  CHECK_STR(TestUtil::shortest(-0.1), "-1.e-1");
  CHECK_STR(TestUtil::shortest(99.95), "9.995e1");
  CHECK_STR(TestUtil::shortest(1e-7), "1.e-7");
  CHECK_STR(TestUtil::shortest(1.5e300), "1.5e300");
  CHECK_STR(TestUtil::shortest(1.5e-300), "1.5e-300");
  srand(1);
  // microcontrollers have no hardware support for double
  for (int j = 0; j < (REDIS_DESKTOP ? 20000 : 2000); j++) {
    // typical sensor values
    double value = (rand() % 200000000 - 100000000) / 1000.0;
    if (value == 0) continue;
    CHECK(strtod(TestUtil::shortest(value).c_str(), nullptr) == value);
    // all values: max error in the last digit
    double any = value * pow(10, rand() % 500 - 250) / 7;
    double back = strtod(TestUtil::shortest(any).c_str(), nullptr);
    CHECK(fabs(back / any - 1) < 1e-15);
  }
}

TEST_CASE(glob) {
  CHECK(match("*", ""));
  CHECK(match("*", "abc"));
  CHECK(match("a*c", "abbbc"));
  CHECK(match("a*b*c", "axxbyybzzc"));
  CHECK(!match("a*c", "abbbd"));
  CHECK(match("h?llo", "hello"));
  CHECK(!match("h?llo", "hllo"));
  CHECK(match("h[ae]llo", "hallo"));
  CHECK(!match("h[ae]llo", "hillo"));
  CHECK(match("h[^e]llo", "hallo"));
  CHECK(!match("h[^e]llo", "hello"));
  CHECK(match("h[a-c]llo", "hbllo"));
  CHECK(match("h[c-a]llo", "hbllo"));
  CHECK(match("a\\*b", "a*b"));
  CHECK(!match("a\\*b", "axb"));
  CHECK(!match("", "a"));
  CHECK(!match("abc", "ab"));
  CHECK(!match("[", "a"));
  CHECK(!match("a[", "a"));
  // must not take exponential time
  std::string text(2000, 'a');
  CHECK(!match("*a*a*a*a*a*a*a*a*b", text.c_str()));
}

/// Parses all commands where the data is provided in chunks
static std::string parse(const std::string& data, size_t chunk) {
  RespRequestParser parser;
  std::string result;
  for (size_t start = 0; start < data.size(); start += chunk) {
    std::string part = data.substr(start, chunk);
    size_t pos = 0;
    while (pos < part.size()) {
      size_t consumed;
      auto rc = parser.parse((const uint8_t*)part.data() + pos,
                             part.size() - pos, consumed);
      pos += consumed;
      if (rc == RespRequestParser::Result::Error) {
        return result + "error: " + parser.error();
      }
      if (rc == RespRequestParser::Result::Ready) {
        for (auto& arg : parser.args()) {
          result += "<" + std::string(arg.data(), arg.size()) + ">";
        }
        result += ";";
        parser.reset();
      }
    }
  }
  return result;
}

TEST_CASE(parser_chunks) {
  std::string binary("a\r\n\0b", 5);
  std::string data = "*2\r\n$3\r\nGET\r\n$1\r\na\r\n*2\r\n$0\r\n\r\n$5\r\n" +
                     binary + "\r\nPING\r\n\r\nset a 'x y'\n*0\r\n*-1\r\nQUIT\r\n";
  std::string expected =
      "<GET><a>;<><" + binary + ">;<PING>;<set><a><x y>;<QUIT>;";
  for (size_t chunk = 1; chunk <= data.size(); chunk++) {
    CHECK(parse(data, chunk) == expected);
  }
}

TEST_CASE(parser_inline) {
  CHECK_STR(parse("a \"b \\x41\\n\\\"\" 'c\\'d' \"\"\r\n", 100),
            "<a><b A\n\"><c'd><>;");
  CHECK_STR(parse("a \"b\r\n", 100), "error: unbalanced quotes in request");
  CHECK_STR(parse("a \"b\"c\r\n", 100), "error: unbalanced quotes in request");
}

TEST_CASE(parser_errors) {
  CHECK_STR(parse("*a\r\n", 100), "error: invalid multibulk length");
  CHECK_STR(parse("*99999999999\r\n", 100), "error: invalid multibulk length");
  CHECK_STR(parse("*1\r\n+a\r\n", 100), "error: expected '$', got '+'");
  CHECK_STR(parse("*1\r\n$-1\r\n", 100), "error: invalid bulk length");
  CHECK_STR(parse("*1\r\n$9999999999\r\n", 100), "error: invalid bulk length");
  CHECK_STR(parse("*1" + std::string(100, '1'), 100),
            "error: too big mbulk count string");
  CHECK_STR(parse("*1\r\n$" + std::string(100, '1'), 100),
            "error: too big bulk count string");
  CHECK_STR(parse(std::string(70000, 'a'), 100),
            "error: too big inline request");
}

int main() { return runTests(); }
