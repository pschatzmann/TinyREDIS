#pragma once
// Tiny test harness: TEST_CASE registers a function, CHECK records failures.
#include <stdio.h>

#include <set>
#include <string>
#include <vector>

#include "TinyREDIS.h"

struct TestCase {
  const char* name;
  void (*fn)();
};

inline std::vector<TestCase>& testCases() {
  static std::vector<TestCase> tests;
  return tests;
}

inline int& testFailures() {
  static int failures = 0;
  return failures;
}

struct TestRegistrar {
  TestRegistrar(const char* name, void (*fn)()) {
    testCases().push_back({name, fn});
  }
};

#define TEST_CASE(name)                                \
  static void name();                                  \
  static TestRegistrar name##_registrar(#name, &name); \
  static void name()

#define CHECK(cond)                                              \
  do {                                                           \
    if (!(cond)) {                                               \
      testFailures()++;                                          \
      printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    }                                                            \
  } while (0)

/// Compares two strings and prints both values on failure
#define CHECK_STR(actual, expected)                                       \
  do {                                                                    \
    std::string _a = (actual);                                            \
    std::string _e = (expected);                                          \
    if (_a != _e) {                                                       \
      testFailures()++;                                                   \
      printf("    FAIL %s:%d: expected '%s' got '%s'\n", __FILE__,        \
             __LINE__, _e.c_str(), _a.c_str());                           \
    }                                                                     \
  } while (0)

/// Limits the size of big test values to the max size which is configured: an
/// inline command must fit into it completely
inline size_t bigSize(size_t size) {
  const size_t limit = REDIS_MAX_BULK - 100;
  return size < limit ? size : limit;
}

/// Runs all tests of the executable
inline int runTests() {
  for (auto& test : testCases()) {
    int before = testFailures();
    test.fn();
    printf("%s %s\n", testFailures() == before ? "ok  " : "FAIL", test.name);
  }
  printf("%d tests, %d failures\n", (int)testCases().size(), testFailures());
  return testFailures() == 0 ? 0 : 1;
}

/// Converts a raw RESP reply into a compact text: OK, 1, "text", nil, [1 "a"]
/// and (error message). This does not depend on the parser of the client.
inline std::string render(const std::string& raw, size_t& pos) {
  size_t eol = raw.find("\r\n", pos);
  if (eol == std::string::npos) return "<incomplete>";
  char type = raw[pos];
  std::string line = raw.substr(pos + 1, eol - pos - 1);
  pos = eol + 2;
  if (type == '+' || type == ':') return line;
  if (type == '-') return "(" + line + ")";
  int len = atoi(line.c_str());
  if (len < 0) return "nil";
  if (type == '$') {
    if (raw.size() < pos + len + 2) return "<incomplete>";
    std::string result = raw.substr(pos, len);
    pos += len + 2;
    return "\"" + result + "\"";
  }
  if (type != '*') return "<invalid>";
  std::string result = "[";
  for (int j = 0; j < len; j++) {
    if (j > 0) result += " ";
    result += render(raw, pos);
  }
  return result + "]";
}

/// Renders all available replies separated by a blank
inline std::string readAll(Client& client) {
  std::string raw, result;
  while (client.available() > 0) {
    uint8_t buffer[512];
    int n = client.read(buffer, sizeof(buffer));
    if (n <= 0) break;
    raw.append((const char*)buffer, n);
  }
  for (size_t pos = 0; pos < raw.size();) {
    if (pos > 0) result += " ";
    result += render(raw, pos);
  }
  return result;
}

/// Session with a database: executes inline commands
class TestSession {
 public:
  explicit TestSession(RedisDatabase& db) : connection(db) {
    connection.connect("", 0);
  }

  std::string operator()(const std::string& cmd) {
    std::string line = cmd + "\r\n";
    connection.write((const uint8_t*)line.data(), line.size());
    return receive();
  }

  std::string receive() { return readAll(connection); }

  RedisLocalConnection connection;
};

/// Complete content of a database as text
inline std::string dump(RedisDatabase& db) {
  RedisLocalConnection connection(db);
  RedisClient redis(connection);
  redis.begin("local");
  std::set<std::string> keys;
  for (auto& key : redis.keys("*")) keys.insert(key.str());
  std::string result;
  for (auto& key : keys) {
    std::string type = redis.type(key).str();
    result += key + "=" + type;
    if (redis.ttl(key).toInt() >= 0) result += " expires";
    RedisReply value = type == "string" ? redis.get(key)
                       : type == "list" ? redis.lrange(key, 0, -1)
                       : type == "hash" ? redis.hgetAll(key)
                       : type == "set"
                           ? redis.smembers(key)
                           : redis.command("ZRANGE", key, 0, -1, "WITHSCORES");
    if (value.isError()) result += " ERROR";
    result += " <" + value.str() + ">";
    for (auto& item : value) result += " <" + item.str() + ">";
    result += "\n";
  }
  return result;
}
