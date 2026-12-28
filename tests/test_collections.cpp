// Tests for the collections. By default we use a local database: if
// REDIS_TEST_NETWORK is defined we use the server at the port REDIS_TEST_PORT
// and the content of its database is deleted!
#ifdef REDIS_TEST_NETWORK
#include <WiFi.h>
#include <WiFiClient.h>
#endif

#include <algorithm>
#include <numeric>

#include "RedisCollections.h"
#include "TestHarness.h"

#ifdef REDIS_TEST_NETWORK
static uint16_t testPort() { return (uint16_t)atoi(getenv("REDIS_TEST_PORT")); }

struct Fixture {
  WiFiClient net, net2;
  RedisClient redis{net}, other{net2};
  Fixture() {
    CHECK(redis.begin("127.0.0.1", testPort()));
    CHECK(other.begin("127.0.0.1", testPort()));
    CHECK(redis.flushDb());
  }
};
#else
struct Fixture {
  RedisDatabase db;
  RedisLocalConnection net{db}, net2{db};
  RedisClient redis{net}, other{net2};
  Fixture() {
    CHECK(redis.begin("local"));
    CHECK(other.begin("local"));
  }
};
#endif

struct Position {
  int x = 0;
  int y = 0;
};

namespace tinyredis {
/// Own type: stored as readable text
template <>
struct RedisConverter<Position> {
  static std::string toRedis(const Position& p) {
    return std::to_string(p.x) + "," + std::to_string(p.y);
  }
  static bool fromRedis(const std::string& text, Position& p) {
    return sscanf(text.c_str(), "%d,%d", &p.x, &p.y) == 2;
  }
};
}  // namespace tinyredis

TEST_CASE(key_functions) {
  Fixture f;
  RedisKey key(f.redis, "a");
  CHECK_STR(key.key(), "a");
  CHECK(!key.exists());
  CHECK(key.ttl() == -2);
  CHECK(!key.expire(10));
  CHECK(!key.rename("b"));
  CHECK_STR(key.lastError(), "ERR no such key");
  CHECK_STR(key.key(), "a");
  f.redis.set("a", 1);
  CHECK(key.exists());
  CHECK(key.ttl() == -1);
  CHECK(key.expire(100));
  CHECK(key.ttl() > 98 && key.ttl() <= 100);
  CHECK(key.persist());
  CHECK(key.ttl() == -1);
  CHECK(key.rename("b"));
  CHECK_STR(key.key(), "b");
  CHECK(key.exists());
  CHECK(!f.redis.exists("a"));
  CHECK(key.clear());
  CHECK(!key.exists());
  CHECK(key.clear());
}

TEST_CASE(value) {
  Fixture f;
  RedisValue<int> count(f.redis, "count", 7);
  CHECK(count == 7);
  int result = 1;
  CHECK(!count.get(result) && result == 1);
  CHECK(count.setIfAbsent(5));
  CHECK(!count.setIfAbsent(6));
  CHECK(count.get(result) && result == 5);
  CHECK(++count == 6);
  CHECK(count++ == 6);
  CHECK(--count == 6);
  CHECK(count-- == 6);
  CHECK((count += 10) == 15);
  CHECK((count -= 20) == -5);
  CHECK(count.exchange(3) == -5);
  CHECK(count.set(4, 100));
  CHECK(count.ttl() > 98);
  RedisValue<int> copy(f.other, "copy");
  copy = count;
  CHECK(f.redis.get("copy").toInt() == 4);
  // changes of other clients
  RedisValue<int> same(f.other, "count");
  ++same;
  CHECK(count == 5);

  RedisValue<float> temp(f.redis, "temp");
  CHECK(temp == 0.0f);
  temp = 21.5;
  CHECK(temp == 21.5f);
  CHECK((temp += 0.1f) == 21.6f);
  CHECK_STR(f.redis.get("temp").str(), "21.6");
  RedisValue<bool> flag(f.redis, "flag");
  CHECK(!flag);
  flag = true;
  CHECK(flag);
  RedisValue<String> text(f.redis, "text", "none");
  CHECK(text.get() == "none");
  text = "hello";
  CHECK(text.get() == "hello");
  RedisValue<std::string> binary(f.redis, "binary");
  binary = std::string("a\0b", 3);
  CHECK(binary.get() == std::string("a\0b", 3));
  RedisValue<uint64_t> big(f.redis, "big");
  big = 1ULL << 62;
  CHECK(big == 1ULL << 62);
}

TEST_CASE(value_conversion_errors) {
  Fixture f;
  f.redis.set("a", "hello");
  RedisValue<int> number(f.redis, "a", 9);
  CHECK(number == 9);
  CHECK_STR(number.lastError(), "ERR the value can not be converted");
  RedisValue<uint8_t> small(f.redis, "a", 9);
  for (const char* text : {"256", "-1", "1.5", ""}) {
    f.redis.set("a", text);
    CHECK(small == 9);
  }
  f.redis.set("a", 255);
  CHECK(small == 255);
  RedisValue<int8_t> negative(f.redis, "a", 9);
  CHECK(negative == 9);
  f.redis.set("a", -128);
  CHECK(negative == -128);
  // wrong type
  f.redis.rpush("list", 1);
  RedisValue<int> list(f.redis, "list", 9);
  CHECK(list == 9);
  CHECK(++list == 9);
}

TEST_CASE(map) {
  Fixture f;
  RedisMap<String, float> sensors(f.redis, "sensors");
  CHECK(sensors.empty());
  CHECK(sensors.begin() == sensors.end());
  sensors["temperature"] = 21.5;
  sensors["humidity"] = 60;
  CHECK(sensors["temperature"] == 21.5f);
  CHECK(sensors.size() == 2);
  CHECK(sensors["nix"] == 0.0f);
  CHECK(!sensors.contains("nix"));
  CHECK(sensors.contains("humidity"));
  float value = 1;
  CHECK(!sensors.get("nix", value) && value == 1);
  CHECK(sensors.get("humidity", value) && value == 60);
  CHECK((sensors["temperature"] += 0.5) == 22.0f);
  CHECK((sensors["temperature"] -= 1) == 21.0f);
  sensors["copy"] = sensors["temperature"];
  CHECK(f.redis.hget("sensors", "copy").toInt() == 21);
  CHECK(sensors.erase("copy") == 1);
  CHECK(sensors.erase("copy") == 0);
  float sum = 0;
  int count = 0;
  for (auto& entry : sensors) {
    CHECK(entry.first == "temperature" || entry.first == "humidity");
    sum += entry.second;
    count++;
  }
  CHECK(sum == 81 && count == 2);
  CHECK(sensors.clear());
  CHECK(sensors.empty());

  RedisMap<int, long> counters(f.redis, "counters");
  CHECK(++counters[5] == 1);
  CHECK(counters.increment(5, 10) == 11);
  CHECK(--counters[5] == 10);
  CHECK(counters.keys() == std::vector<int>{5});
  CHECK(counters.values() == std::vector<long>{10});
}

TEST_CASE(map_with_many_entries) {
  Fixture f;
  RedisMap<int, std::string> map(f.redis, "m");
  std::vector<std::pair<int, std::string>> data;
  for (int j = 0; j < 600; j++) data.emplace_back(j, "value" + std::to_string(j));
  CHECK(map.insert(data.begin(), data.end()));
  CHECK(map.size() == 600);
  std::set<int> found;
  for (auto& entry : map) {
    CHECK(entry.second == "value" + std::to_string(entry.first));
    found.insert(entry.first);
  }
  CHECK(found.size() == 600);
  CHECK(map.set({{1, "a"}, {2, "b"}}));
  CHECK_STR(map.get(2), "b");
  CHECK(map.insert({{1, "x"}, {2, "x"}}));  // like the STL: no change
  CHECK_STR(map.get(2), "b");
  CHECK(map.size() == 600);
}

TEST_CASE(ring_buffer) {
  Fixture f;
  RedisRingBuffer<float> history(f.redis, "history", 5, true);
  CHECK(history.empty() && history.capacity() == 5);
  CHECK(history.back() == 0);
  for (int j = 0; j < 4; j++) CHECK(history.push_back(j + 0.5));
  CHECK(!history.full());
  CHECK(history.size() == 4);
  for (int j = 4; j < 12; j++) CHECK(history.push_back(j + 0.5));
  CHECK(history.full());
  CHECK(history.size() == 5);
  CHECK(history.front() == 7.5f && history.back() == 11.5f);
  CHECK(history[1] == 8.5f);
  float value = 1;
  CHECK(!history.get(5, value) && value == 1);
  CHECK(history.last(2) == (std::vector<float>{10.5, 11.5}));
  CHECK(history.last(100).size() == 5);
  CHECK(history.last(0).empty());
  float expected = 7.5;
  for (float entry : history) CHECK(entry == expected++);
  CHECK(expected == 12.5f);

  RedisRingBuffer<int> big(f.redis, "big", 100, true);
  std::vector<int> data;
  for (int j = 0; j < 250; j++) data.push_back(j);
  CHECK(big.push_back(data.begin(), data.end()));
  CHECK(big.size() == 100);
  int next = 150;
  for (int entry : big) CHECK(entry == next++);
  CHECK(next == 250);
}

TEST_CASE(ring_buffer_full) {
  Fixture f;
  RedisRingBuffer<int> in(f.redis, "ring", 3), out(f.other, "ring", 3);
  int value = 0;
  CHECK(!out.pop_front() && !out.pop_front(value) && !out.pop_back());
  CHECK(in.push_back(1) && in.push_back(2) && in.push_back(3));
  CHECK(in.full());
  CHECK(!in.push_back(4));
  CHECK_STR(in.lastError(), "ERR the buffer is full");
  CHECK(in.size() == 3 && in.front() == 1 && in.back() == 3);
  CHECK(out.pop_front());
  CHECK(out.pop_front(value) && value == 2);
  // only the first ones do fit
  CHECK(!in.push_back({5, 6, 7}));
  CHECK(std::vector<int>(in.begin(), in.end()) == (std::vector<int>{3, 5, 6}));
  std::vector<int> many(100, 1);
  CHECK(!in.push_back(many.begin(), many.end()));
  CHECK(in.size() == 3);
  CHECK(out.pop_back() && in.push_back(8) && in.back() == 8);
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    CHECK(in.push_back(9));  // the result is not known yet
    CHECK(tx.commit());
  }
  CHECK(in.size() == 3 && in.back() == 8);
  RedisMap<int, long> numbers(f.redis, "n");
  CHECK(numbers.set(1, 2) && numbers.get(1) == 2);
}

TEST_CASE(queue) {
  Fixture f;
  RedisQueue<Position> in(f.redis, "queue"), out(f.other, "queue");
  Position p;
  CHECK(!out.pop(p));
  CHECK(!out.front(p));
  Position a, b;
  a.x = 1;
  b.x = 2;
  b.y = -3;
  CHECK(in.push(a));
  CHECK(in.push(b));
  CHECK_STR(f.redis.lrange("queue", 0, -1)[1].str(), "2,-3");
  CHECK(out.size() == 2);
  CHECK(out.front(p) && p.x == 1);
  CHECK(out.pop(p) && p.x == 1);
  CHECK(out.pop(p) && p.x == 2 && p.y == -3);
  CHECK(!out.pop(p));
  CHECK(in.empty());

  RedisQueue<int> numbers(f.redis, "numbers");
  std::vector<int> data;
  for (int j = 0; j < 48; j++) data.push_back(j);
  CHECK(numbers.push(data.begin(), data.end()));
  int sum = 0;
  for (int n : numbers) sum += n;
  CHECK(sum == 47 * 48 / 2);
  int number;
  for (int j = 0; j < 48; j++) CHECK(numbers.pop(number) && number == j);
  CHECK(!numbers.pop(number));
}

TEST_CASE(collection_errors) {
  Fixture f;
  f.redis.set("text", "x");
  RedisQueue<int> queue(f.redis, "text");
  const char* error = "WRONGTYPE Operation against a key holding the wrong kind of value";
  int data[] = {1, 2, 3};
  CHECK(!queue.push(1));
  CHECK_STR(queue.lastError(), error);
  CHECK(!queue.push(data, data + 3));
  CHECK(!queue.pop(data[0]));
  CHECK(queue.size() == 0);
  CHECK(queue.begin() == queue.end());
  RedisRingBuffer<int> ring(f.redis, "text", 3);
  CHECK(!ring.push_back(1));
  RedisMap<int, int> map(f.redis, "text");
  CHECK(!map.set(1, 1));
  CHECK(!map.insert({{1, 1}, {2, 2}}));
  CHECK(map.begin() == map.end());
  CHECK_STR(map.lastError(), error);
  CHECK(f.redis.ping());
  // the pipeline is used by the sketch
  RedisQueue<int> good(f.redis, "good");
  f.redis.send("PING");
  CHECK(!good.push(data, data + 3));
  CHECK_STR(good.lastError(), "ERR there are open replies: call receive()");
  CHECK_STR(f.redis.receive().str(), "PONG");
  CHECK(good.push(data, data + 3));
  // no connection
  f.redis.end();
  CHECK(!good.push(1));
  CHECK(!good.push(data, data + 3));
  CHECK(good.empty());
  for (int n : good) CHECK(n < 0);
}

TEST_CASE(string) {
  Fixture f;
  RedisString text(f.redis, "s");
  CHECK(text.empty());
  CHECK_STR(text.str(), "");
  CHECK(text[0] == 0);
  text = "Hello";
  text += " World";
  text += String("!");
  CHECK_STR(text.str(), "Hello World!");
  CHECK(text.size() == 12 && text.length() == 12);
  CHECK(text[4] == 'o' && text[12] == 0);
  CHECK_STR(text.substr(6), "World!");
  CHECK_STR(text.substr(6, 5), "World");
  CHECK_STR(text.substr(6, 0), "");
  CHECK_STR(text.substr(50, 5), "");
  CHECK(text.overwrite(6, "Redis"));
  CHECK_STR(text, "Hello Redis!");
  RedisString copy(f.other, "copy");
  copy = text;
  CHECK_STR(f.redis.get("copy").str(), "Hello Redis!");
  CHECK(copy.assign(std::string("a\0b", 3)));
  CHECK(copy.size() == 3 && copy[1] == 0 && copy[2] == 'b');
}

TEST_CASE(bitset) {
  Fixture f;
  RedisBitset bits(f.redis, "bits", 20);
  CHECK(bits.size() == 20);
  CHECK(bits.none() && !bits.any() && !bits.all());
  bits[3] = true;
  CHECK(bits.set(19));
  CHECK(bits[3] && bits.test(19) && !bits[4]);
  CHECK(bits.count() == 2 && bits.any());
  bits[4] = bits[3];
  CHECK(bits[4]);
  CHECK(bits.reset(3));
  CHECK(!bits[3]);
  CHECK(!bits.exchange(3, true));
  CHECK(bits.exchange(3, true));
  CHECK(!bits.set(20));
  CHECK_STR(bits.lastError(), "ERR index out of range");
  CHECK(!bits.test(20));
  for (size_t j = 0; j < bits.size(); j++) bits[j] = true;
  CHECK(bits.all());
  CHECK(bits.reset());
  CHECK(bits.none());
}

TEST_CASE(vector_and_deque) {
  Fixture f;
  RedisVector<int> vector(f.redis, "v");
  int data[] = {1, 2, 3};
  CHECK(vector.push_back(data, data + 3));
  CHECK(vector.push_back(4));
  CHECK(vector.size() == 4);
  CHECK(vector.front() == 1 && vector.back() == 4);
  vector[1] = 20;
  vector[2] = vector[1];
  CHECK(vector[1] == 20 && vector[2] == 20);
  CHECK(!vector.set(4, 1));
  CHECK_STR(vector.lastError(), "ERR index out of range");
  int value = 0;
  CHECK(!vector.get(4, value) && value == 0);
  CHECK(vector.get(0, value) && value == 1);
  CHECK(vector.slice(1, 3) == (std::vector<int>{20, 20}));
  CHECK(vector.slice(2, 2).empty());
  CHECK(vector.pop_back(value) && value == 4);
  CHECK(vector.assign(data + 1, data + 3));
  std::vector<int> all(vector.begin(), vector.end());
  CHECK(all == (std::vector<int>{2, 3}));

  RedisDeque<std::string> deque(f.redis, "d");
  std::string text;
  CHECK(!deque.pop_front(text) && !deque.pop_back(text));
  CHECK(deque.push_back("b"));
  CHECK(deque.push_front("a"));
  CHECK(deque.push_back("c"));
  CHECK_STR(deque[0], "a");
  CHECK(deque.pop_front(text) && text == "a");
  CHECK(deque.pop_back(text) && text == "c");
  CHECK(deque.size() == 1);
}

TEST_CASE(set) {
  Fixture f;
  RedisSet<std::string> a(f.redis, "a"), b(f.redis, "b"), c(f.redis, "c");
  CHECK(a.insert("x"));
  CHECK(!a.insert("x"));
  CHECK(a.insert({"y", "z"}));
  CHECK(b.insert({"z", "w"}));
  CHECK(a.size() == 3);
  CHECK(a.contains("y") && !a.contains("w"));
  CHECK(a.intersection(b) == std::vector<std::string>{"z"});
  CHECK(a.unionWith(b).size() == 4);
  CHECK(a.difference(b).size() == 2);
  CHECK(c.assignUnion(a, b) && c.size() == 4);
  CHECK(c.assignIntersection(a, b) && c.size() == 1);
  CHECK(c.assignDifference(b, a) && c.contains("w") && c.size() == 1);
  CHECK(a.erase("x") == 1 && a.erase("x") == 0);
  std::string value;
  CHECK(c.pop(value) && value == "w");
  CHECK(!c.pop(value));
  CHECK(c.empty());

  RedisSet<int> many(f.redis, "many");
  std::vector<int> data;
  for (int j = 0; j < 700; j++) data.push_back(j * 7);
  CHECK(many.insert(data.begin(), data.end()));
  std::set<int> found(many.begin(), many.end());
  CHECK(found == std::set<int>(data.begin(), data.end()));
}

TEST_CASE(sorted_set) {
  Fixture f;
  RedisSortedSet<std::string> log(f.redis, "log");
  double score = 5;
  CHECK(!log.score("a", score) && score == 5);
  CHECK(log.rank("a") == -1);
  CHECK(log.insert(1700000000123.0, "a"));
  CHECK(log.insert({{2.5, "b"}, {-1, "c"}, {2.5, "d"}}));
  CHECK(log.size() == 4);
  CHECK(log.score("a", score) && score == 1700000000123.0);
  CHECK(log.rank("c") == 0 && log.rank("a") == 3);
  CHECK(log.contains("b") && !log.contains("x"));
  CHECK(log.count(0, 10) == 2);
  auto range = log.range(0, INFINITY);
  CHECK(range.size() == 3 && range[0].second == "b" && range[2].second == "a");
  CHECK(log.range(-INFINITY, INFINITY, 1).size() == 1);
  CHECK_STR(log.lowest(1)[0].second, "c");
  CHECK_STR(log.highest(2)[1].second, "d");
  CHECK(log.lowest(0).empty());
  CHECK(log.increment("c", 1.5) == 0.5);
  CHECK(log.eraseRange(0, 3) == 3);
  CHECK(log.erase("a") == 1);
  CHECK(log.empty());
  std::vector<std::pair<double, std::string>> data;
  for (int j = 0; j < 48; j++) data.emplace_back(100 - j, std::to_string(j));
  CHECK(log.insert(data.begin(), data.end()));
  int next = 47;
  for (auto& entry : log) {
    CHECK(entry.first == 100 - next);
    CHECK_STR(entry.second, std::to_string(next--));
  }
  CHECK(next == -1);
}

TEST_CASE(priority_queue) {
  Fixture f;
  RedisPriorityQueue<String> tasks(f.redis, "tasks");
  RedisPriorityQueue<String, std::greater<double>> first(f.other, "tasks");
  String task;
  double priority = 0;
  CHECK(!tasks.pop(task) && !tasks.top(task));
  CHECK(tasks.push("low", 1));
  CHECK(tasks.push("high", 10));
  CHECK(tasks.push("middle", 5));
  CHECK(tasks.push("middle", 6));
  CHECK(tasks.size() == 3);
  CHECK(tasks.top(task, priority) && task == "high" && priority == 10);
  CHECK(first.top(task) && task == "low");
  CHECK(first.pop(task, priority) && task == "low" && priority == 1);
  CHECK(tasks.pop(task) && task == "high");
  CHECK(tasks.pop(task) && task == "middle");
  CHECK(tasks.empty());
}

TEST_CASE(keys) {
  Fixture f;
  RedisKeys all(f.redis), sensors(f.redis, "sensor:*");
  CHECK(all.begin() == all.end());
  std::set<std::string> expected;
  for (int j = 0; j < 100; j++) {
    std::string name = (j % 2 ? "sensor:" : "x") + std::to_string(j);
    f.redis.set(name, j);
    if (j % 2) expected.insert(name);
  }
  CHECK(std::set<std::string>(sensors.begin(), sensors.end()) == expected);
  CHECK(std::set<std::string>(all.begin(), all.end()).size() == 100);
}

TEST_CASE(server_functions) {
  Fixture f;
  CHECK(f.redis.setName("me"));
  CHECK_STR(f.redis.command("CLIENT", "GETNAME").str(), "me");
#if REDIS_DESKTOP
  CHECK(f.redis.time() > 1700000000);
#endif
}

TEST_CASE(topic) {
  Fixture f;
  RedisTopic<int> out(f.redis, "t1"), in(f.other, "t1");
  RedisTopic<String> out2(f.redis, "t2"), in2(f.other, "t2");
  std::string log;
  CHECK(in.subscribe([&](const int& value) { log += std::to_string(value) + ";"; }));
  CHECK(in2.subscribe([&](const String& value) { log += std::string(value.c_str()) + ";"; }));
  auto wait = [&](size_t size) {
    uint32_t start = millis();
    while (log.size() < size && millis() - start < 3000) in.doLoop();
  };
  CHECK(out.publish(5) == 1);
  CHECK(out2.publish("on") == 1);
  CHECK(f.redis.publish("t1", "invalid").toInt() == 1);
  CHECK(out.publish(6) == 1);
  wait(7);
  CHECK_STR(log, "5;on;6;");
  // the connection is lost: both topics are subscribed again
  f.net2.stop();
  uint32_t start = millis();
  while (!in.doLoop() && millis() - start < 3000) delay(10);
  CHECK(f.other.subscriptions() == 2);
  log.clear();
  CHECK(out2.publish("off") >= 1);
  wait(4);
  CHECK_STR(log, "off;");
  CHECK(in.unsubscribe());
  CHECK(in2.unsubscribe());
  CHECK(f.other.ping());
  CHECK(out.publish(7) == 0);
}

TEST_CASE(transaction) {
  Fixture f;
  RedisValue<int> a(f.redis, "a"), b(f.redis, "b"), other(f.other, "a");
  RedisVector<int> list(f.redis, "l");
  RedisMap<int, int> map(f.redis, "m");
  a = 100;
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    CHECK(a.set(70));
    b += 30;
    int data[] = {1, 2};
    CHECK(list.push_back(data, data + 2));
    CHECK(map.set(1, 2));
    // no values are available and loops must end
    int value = 5;
    CHECK(!a.get(value) && value == 5);
    CHECK_STR(a.lastError(), "ERR values are not available in a transaction");
    for (auto& entry : map) CHECK(entry.first < 0);
    for (int entry : list) CHECK(entry < 0);
    CHECK(RedisValue<String>(f.redis, "a").get() == "");
    // others do not see the changes
    CHECK(other == 100);
    CHECK(tx.commit());
    CHECK(tx.results().size() == 9);
    CHECK(!tx.commit());
  }
  CHECK(other == 70 && b == 30 && list.size() == 2 && map.size() == 1);
  // changed by others
  for (int j = 0; j < 2; j++) {
    RedisTransaction tx(f.redis);
    CHECK(tx.watch(a));
    int value = a;
    if (j == 0) other = 50;
    CHECK(tx.begin());
    a = value + 1;
    CHECK(tx.commit() == (j == 1));
  }
  CHECK(a == 51);
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    a = 1;
  }  // is not committed
  CHECK(a == 51);
  // errors: nothing is executed
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    a = 1;
    CHECK(f.redis.command("NIX").isError());
    CHECK(!tx.commit());
  }
  CHECK(a == 51);
  // connection lost: must not be executed outside of the transaction
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    f.net.stop();
    CHECK(!a.set(1));
    CHECK(!b.set(1));
    CHECK(!tx.commit());
  }
  CHECK(a == 51 && b == 30);
}

TEST_CASE(stl_value) {
  Fixture f;
  RedisValue<int> a(f.redis, "a");
  a.store(5);
  CHECK(a.load() == 5);
  CHECK(a.fetch_add(3) == 5 && a.fetch_sub(1) == 8 && a == 7);
  CHECK(a.expire(100));
  int expected = 6;
  CHECK(!a.compare_exchange_strong(expected, 10) && expected == 7);
  CHECK(a.compare_exchange_strong(expected, 10) && a == 10);
  CHECK(a.ttl() > 90);
  RedisValue<float> b(f.redis, "b", 1.5);
  float number = 1.5;
  CHECK(b.compare_exchange_weak(number, 2.5) && b == 2.5f);
}

TEST_CASE(stl_string) {
  Fixture f;
  RedisString s(f.redis, "s");
  s = "Hello World";
  CHECK(s.push_back('!'));
  CHECK(s == "Hello World!" && s != "x");
  CHECK(s.front() == 'H' && s.back() == '!' && s.at(1) == 'e');
  CHECK(s.compare("Hello") > 0);
  CHECK(s.find("o") == 4 && s.find("o", 5) == 7 && s.rfind("o") == 7);
  CHECK(s.find("x") == RedisString::npos && s.contains("World"));
  CHECK(s.starts_with("Hell") && !s.starts_with("ell"));
  CHECK(s.ends_with("ld!") && !s.ends_with("x"));
  CHECK(s.expire(100));
  CHECK(s.pop_back() && s.erase(5, 6) && s == "Hello");
  CHECK(s.insert(0, "> ") && s.replace(2, 1, "JJ") && s == "> JJello");
  CHECK(!s.insert(99, "x"));
  CHECK_STR(s.lastError(), "ERR index out of range");
  CHECK(s.resize(3) && s.resize(5, '.') && s == "> J..");
  CHECK(s.ttl() > 90);
  std::string big;
  for (int j = 0; j < 5000; j++) big.push_back((char)('a' + j % 26));
  s = big;
  CHECK(std::string(s.begin(), s.end()) == big);
  CHECK(s.clear() && !s.pop_back() && s.begin() == s.end());
}

TEST_CASE(stl_bitset) {
  Fixture f;
  RedisBitset bits(f.redis, "bits", 10);
  CHECK_STR(bits.to_string(), "0000000000");
  CHECK(bits.set(0) && bits.set(9));
  CHECK_STR(bits.to_string(), "1000000001");
  CHECK(bits.to_ulong() == 513 && bits.to_ullong() == 513);
  CHECK(bits.flip(1) && bits.flip(9));
  CHECK(bits.to_ulong() == 3);
  CHECK(bits.flip());
  CHECK(bits.count() == 8 && !bits[0] && bits[9]);
  CHECK(bits.set() && bits.all() && bits.count() == 10);
  CHECK(bits.flip() && bits.none());
  CHECK(!bits.flip(10));
}

TEST_CASE(stl_vector) {
  Fixture f;
  RedisVector<int> v(f.redis, "v");
  using Data = std::vector<int>;
  auto content = [&]() { return Data(v.begin(), v.end()); };
  CHECK(v.insert(0, 1));
  v = {1, 2, 2, 3};
  CHECK(content() == (Data{1, 2, 2, 3}));
  CHECK(v.insert(2, 9) && content() == (Data{1, 2, 9, 2, 3}));
  CHECK(v.insert(0, 0) && v.insert(6, 4) && content() == (Data{0, 1, 2, 9, 2, 3, 4}));
  CHECK(!v.insert(8, 1));
  CHECK_STR(v.lastError(), "ERR index out of range");
  CHECK(v.erase(3) == 1 && content() == (Data{0, 1, 2, 2, 3, 4}));
  CHECK(v.erase(1, 4) == 3 && content() == (Data{0, 3, 4}));
  CHECK(v.erase(2, 10) == 1 && v.erase(2) == 0 && v.erase(1, 1) == 0);
  CHECK(v.resize(4, 7) && content() == (Data{0, 3, 7, 7}));
  CHECK(v.resize(1) && v.size() == 1);
  CHECK(v.assign(3, 5) && content() == (Data{5, 5, 5}));
  CHECK(v.emplace_back(6) && v.push_back({7, 8}) && v.at(5) == 8);
  CHECK(v.pop_back() && v.back() == 7);
  CHECK(v.resize(0) && v.empty() && !v.pop_back());
  Data data;
  for (int j = 0; j < 100; j++) data.push_back(j);
  CHECK(v.assign(data.begin(), data.end()));
  CHECK(Data(v.rbegin(), v.rend()) == Data(data.rbegin(), data.rend()));
  CHECK(Data(v.cbegin(), v.cend()) == data);
  CHECK(std::find(v.begin(), v.end(), 50) != v.end());
  CHECK(std::find(v.begin(), v.end(), 500) == v.end());
  CHECK(std::accumulate(v.begin(), v.end(), 0) == 4950);
  CHECK(v.erase(10, 90) == 80 && v.size() == 20 && v[10] == 90);
  auto it = v.begin();
  CHECK(*it++ == 0 && *it == 1);

  RedisDeque<std::string> d(f.redis, "d");
  d = {"b", "c"};
  std::vector<std::string> front = {"a", "z"};
  CHECK(d.push_front(front.begin(), front.end()));
  CHECK(d.front() == "z" && d.size() == 4);
  CHECK(d.pop_front() && d.front() == "a");
  CHECK(d.emplace_front(3, 'x') && d.front() == "xxx");
}

TEST_CASE(stl_queues) {
  Fixture f;
  RedisQueue<std::string> q(f.redis, "q");
  std::string text;
  CHECK(!q.pop() && !q.back(text));
  CHECK(q.push({"a", "b"}) && q.emplace(2, 'c'));
  CHECK(q.back(text) && text == "cc");
  CHECK(q.pop() && q.front(text) && text == "b");
  RedisRingBuffer<int> r(f.redis, "r", 3, true);
  CHECK(r.push_back({1, 2, 3, 4}) && r.emplace_back(5));
  CHECK(r.at(0) == 3 && *r.rbegin() == 5);
  int value;
  CHECK(r.pop_front(value) && value == 3 && r.pop_back(value) && value == 5);
  RedisPriorityQueue<int> p(f.redis, "p");
  CHECK(!p.pop() && p.emplace(1, 1) && p.push(2, 2) && p.pop());
  CHECK(p.top(value) && value == 1);
}

TEST_CASE(stl_map_and_set) {
  Fixture f;
  RedisMap<std::string, int> m(f.redis, "m");
  m = {{"a", 1}, {"b", 2}};
  CHECK(m.size() == 2 && m.at("a") == 1 && m.count("a") == 1 && m.count("x") == 0);
  CHECK(!m.insert({"a", 5}) && !m.emplace("a", 5) && !m.try_emplace("a", 5) && m["a"] == 1);
  CHECK(m.emplace("c", 3));
  CHECK(m.insert_or_assign("a", 5) && m["a"] == 5);
  auto it = m.find("b");
  CHECK(it != m.end() && it->second == 2 && ++it == m.end());
  CHECK(m.find("x") == m.end());
  m = {{"z", 1}};
  CHECK(m.size() == 1);

  RedisSet<int> s(f.redis, "s");
  s = {1, 2, 2};
  CHECK(s.size() == 2 && s.count(1) == 1 && s.count(3) == 0);
  CHECK(s.emplace(3) && !s.emplace(3));
  CHECK(*s.find(3) == 3 && s.find(4) == s.end());

  RedisSortedSet<std::string> z(f.redis, "z");
  z = {{1, "a"}, {2, "b"}, {2, "c"}, {3, "d"}};
  CHECK(z.count(2) == 2);
  CHECK(z.insert({4, "e"}) && z.emplace(5, "f"));
  CHECK(z.lower_bound(2)->second == "b" && z.upper_bound(2)->second == "d");
  CHECK(z.upper_bound(5) == z.end() && z.lower_bound(0) == z.begin());
  std::string text;
  for (auto pos = z.lower_bound(2), last = z.upper_bound(3); pos != last; ++pos) text += pos->second;
  CHECK_STR(text, "bcd");
  auto same = z.equal_range(2);
  CHECK(std::distance(same.first, same.second) == 2);
  CHECK(z.find("c")->first == 2 && z.find("x") == z.end());
  text.clear();
  for (auto pos = z.rbegin(); pos != z.rend(); ++pos) text += pos->second;
  CHECK_STR(text, "fedcba");
}

/// Changes at the same time must not be lost
TEST_CASE(conflicts) {
  Fixture f;
  RedisString s(f.redis, "s");
  RedisVector<int> v(f.redis, "v");
  s = "abc";
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    CHECK(!s.insert(0, "x"));
    CHECK(!v.insert(1, 1));
    CHECK(v.erase(0) == 0);
    CHECK_STR(v.lastError(), "ERR this is not possible in a transaction");
  }
  // the connection can be used normally afterwards
  CHECK(s.insert(0, "x") && s == "xabc");
  RedisVector<int> text(f.redis, "s");
  CHECK(!text.insert(1, 1) && text.erase(0) == 0 && !text.resize(5));
  CHECK(s == "xabc");
}

template <typename Cache>
static std::string content(const Cache& cache) {
  std::string result;
  for (auto& entry : cache) {
    result += std::string(entry.first.c_str()) + "=" + std::to_string(entry.second) + ";";
  }
  return result;
}

TEST_CASE(lru_cache) {
  Fixture f;
  RedisLRUCache<String, int> cache(f.redis, "c", 3), same(f.other, "c", 3);
  int value = -1;
  CHECK(cache.capacity() == 3 && cache.empty() && !cache.full());
  CHECK(!cache.get("a", value) && value == -1 && cache.get("a") == 0);
  CHECK(cache.erase("a") == 0 && content(cache) == "");
  CHECK(cache.put("a", 1) && cache.put("b", 2) && cache.put("c", 3));
  CHECK(cache.full());
  CHECK_STR(content(cache), "c=3;b=2;a=1;");
  // using an entry protects it from being removed
  CHECK(same.get("a", value) && value == 1);
  CHECK_STR(content(cache), "a=1;c=3;b=2;");
  CHECK(cache.put("d", 4));
  CHECK_STR(content(cache), "d=4;a=1;c=3;");
  CHECK(!cache.contains("b") && cache.contains("c") && cache.size() == 3);
  // these do not change the order
  CHECK(cache.peek("c", value) && value == 3 && !cache.peek("b", value));
  CHECK_STR(content(cache), "d=4;a=1;c=3;");
  // replacing a value does not remove anything: last, middle and first
  CHECK(cache.put("c", 30) && cache.put("d", 40) && cache.put("d", 41));
  CHECK_STR(content(cache), "d=41;c=30;a=1;");
  CHECK(same.erase("c") == 1 && same.erase("c") == 0);
  CHECK_STR(content(cache), "d=41;a=1;");
  CHECK(cache.put("e", 5) && cache.size() == 3);
  // a miss has no impact on the following commands
  CHECK(!cache.get("x", value) && f.redis.llen("c:lru").toInt() == 3);
  CHECK(cache.expire(100) && cache.ttl() > 90 && f.redis.ttl("c:lru").toInt() > 90);
  CHECK(cache.put("e", 6) && cache.ttl() > 90);
  CHECK(cache.persist() && cache.ttl() == -1 && f.redis.ttl("c:lru").toInt() == -1);
  CHECK(cache.rename("c2") && !same.exists() && !f.redis.exists("c:lru"));
  CHECK_STR(content(cache), "e=6;d=41;a=1;");
  // the values have expired before the order
  CHECK(f.redis.del("c2").toInt() == 1);
  CHECK(cache.put("n", 1) && f.redis.llen("c2:lru").toInt() == 1);
  CHECK(cache.clear() && !cache.exists() && !f.redis.exists("c2:lru"));
}

TEST_CASE(lru_cache_sizes) {
  Fixture f;
  RedisLRUCache<int, std::string> one(f.redis, "one", 0);
  CHECK(one.capacity() == 1);
  CHECK(one.put(1, "a") && one.put(1, "b") && one.put(2, "c"));
  CHECK(one.size() == 1 && one.get(2) == "c" && !one.contains(1));
  // compare with a simple implementation
  RedisLRUCache<int, int> cache(f.redis, "big", 40);
  std::vector<int> expected;
  auto use = [&](int key) {
    auto it = std::find(expected.begin(), expected.end(), key);
    bool isFound = it != expected.end();
    if (isFound) expected.erase(it);
    return isFound;
  };
  uint32_t seed = 1;
  for (int j = 0; j < 400; j++) {
    seed = seed * 1103515245 + 12345;
    int key = (seed >> 16) % 60, value = 0;
    if (cache.get(key, value)) {
      CHECK(value == key * 2 && use(key));
    } else {
      CHECK(!use(key));
      CHECK(cache.put(key, key * 2));
      if (expected.size() == 40) expected.pop_back();
    }
    expected.insert(expected.begin(), key);
  }
  std::vector<int> actual;
  for (auto& entry : cache) actual.push_back(entry.first);
  CHECK(actual == expected && cache.size() == 40);
  // a smaller capacity removes the surplus entries step by step
  RedisLRUCache<int, int> small(f.redis, "big", 5);
  for (int j = 0; j < 4; j++) CHECK(small.put(100, j));
  CHECK(small.size() == 5 && f.redis.llen("big:lru").toInt() == 5);
  CHECK(small.begin()->first == 100);
}

TEST_CASE(lru_cache_errors) {
  Fixture f;
  RedisLRUCache<String, int> cache(f.redis, "c", 2);
  int value = 5;
  CHECK(cache.put("a", 1));
  {
    RedisTransaction tx(f.redis);
    CHECK(tx.begin());
    CHECK(!cache.put("b", 2) && !cache.get("a", value) && value == 5);
    CHECK_STR(cache.lastError(), "ERR this is not possible in a transaction");
    cache.erase("a");
    CHECK(cache.clear());
    CHECK(tx.commit());
  }
  CHECK(!cache.exists() && !f.redis.exists("c:lru"));
  CHECK(f.redis.set("c", "text"));
  CHECK(!cache.put("a", 1) && !cache.get("a", value) && cache.size() == 0);
  CHECK(!f.redis.exists("c:lru"));
  CHECK(f.redis.del("c").toInt() == 1);
  CHECK(f.redis.hset("c", "a", "text").toInt() == 1);
  CHECK(!cache.get("a", value));
  CHECK_STR(cache.lastError(), "ERR the value can not be converted");
  // no WATCH is left: the change of the other client is no conflict
  CHECK(f.other.hset("c", "z", 1).toInt() == 1);
  CHECK(f.redis.command("MULTI").str() == "OK");
  f.redis.command("PING");
  CHECK(f.redis.command("EXEC").isArray());
}

int main() {
#ifdef REDIS_TEST_NETWORK
  if (getenv("REDIS_TEST_PORT") == nullptr) {
    printf("REDIS_TEST_PORT is not defined (the database will be deleted!)\n");
    return 1;
  }
#endif
  return runTests();
}
