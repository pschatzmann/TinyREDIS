// Tests for the RedisServer with an in-memory network and the RedisClient
#include "MemoryNetwork.h"
#include "TestHarness.h"

struct Fixture {
  MemoryServer network{6379};
  RedisDatabase db;
  RedisServer<MemoryServer> server{network, db};

  Fixture() { server.begin(); }

  /// Client which runs the server while it is waiting for data
  MemoryClient newClient() {
    MemoryClient result;
    result.onIdle = [this]() { server.doLoop(); };
    return result;
  }

  void loop(int count = 5) {
    for (int j = 0; j < count; j++) server.doLoop();
  }
};

TEST_CASE(server_basic) {
  Fixture f;
  MemoryClient c = f.newClient();
  CHECK(c.connect("local", 6379) == 1);
  f.loop();
  CHECK(f.server.connectionCount() == 1);
  c.write("*3\r\n$3\r\nSET\r\n$1\r\na\r\n$1\r\n1\r\n*2\r\n$3\r\nGET\r\n$1\r\na\r\n");
  CHECK_STR(readAll(c), "OK \"1\"");
  // one character at a time
  for (char ch : std::string("*2\r\n$3\r\nGET\r\n$1\r\na\r\n")) {
    c.write((uint8_t)ch);
    f.server.doLoop();
  }
  CHECK_STR(readAll(c), "\"1\"");
  c.write("QUIT\r\nSET a 2\r\n");
  f.loop();
  CHECK(f.server.connectionCount() == 0);
  CHECK_STR(readAll(c), "OK");
  CHECK(!c.connected());
}

TEST_CASE(server_protocol_error_closes_connection) {
  Fixture f;
  MemoryClient c = f.newClient();
  c.connect("local", 6379);
  c.write("*1\r\nabc\r\nPING\r\n");
  CHECK_STR(readAll(c), "(ERR Protocol error: expected '$', got 'a')");
  CHECK(!c.connected());
  CHECK(f.server.connectionCount() == 0);
}

TEST_CASE(server_client_disconnect) {
  Fixture f;
  MemoryClient c = f.newClient();
  c.connect("local", 6379);
  c.write("SUBSCRIBE a\r\n");
  f.loop();
  CHECK(f.server.connectionCount() == 1);
  c.stop();
  f.loop();
  CHECK(f.server.connectionCount() == 0);
  CHECK(f.db.publish("a", "x") == 0);
}

TEST_CASE(server_max_clients) {
  Fixture f;
  std::vector<MemoryClient> clients(REDIS_MAX_CLIENTS);
  for (auto& c : clients) CHECK(c.connect("local", 6379) == 1);
  f.loop(REDIS_MAX_CLIENTS + 1);
  CHECK(f.server.connectionCount() == REDIS_MAX_CLIENTS);
  MemoryClient extra = f.newClient();
  extra.connect("local", 6379);
  CHECK_STR(readAll(extra), "(ERR max number of clients reached)");
  CHECK(!extra.connected());
  // the slot can be used again
  clients[3].stop();
  f.loop();
  MemoryClient next = f.newClient();
  next.connect("local", 6379);
  next.write("PING\r\n");
  f.loop();
  CHECK_STR(readAll(next), "PONG");
}

TEST_CASE(server_idle_timeout) {
  Fixture f;
  f.server.setIdleTimeout(30);
  MemoryClient idle = f.newClient(), sub = f.newClient();
  idle.connect("local", 6379);
  sub.connect("local", 6379);
  sub.write("SUBSCRIBE a\r\n");
  f.loop();
  CHECK(f.server.connectionCount() == 2);
  delay(40);
  f.loop();
  // subscribers are never closed
  CHECK(f.server.connectionCount() == 1);
  CHECK(!idle.connected());
  CHECK(sub.connected());
}

TEST_CASE(server_partial_and_blocked_writes) {
  Fixture f;
  MemoryClient c = f.newClient(), slow = f.newClient();
  c.connect("local", 6379);
  c.in->maxWrite = 7;
  std::string value(bigSize(10000), 'v');
  c.write("SET a " + value + "\r\n");
  // the test client also accepts only 1000 bytes per write
  for (size_t pos = 1000; pos < value.size() + 8; pos += 1000) {
    std::string cmd = "SET a " + value + "\r\n";
    c.write(cmd.substr(pos));
  }
  f.loop(100);
  CHECK_STR(readAll(c), "OK");
  c.write("GET a\r\n");
  f.loop();
  CHECK(readAll(c) == "\"" + value + "\"");
  // a subscriber which does not read must not block the server for ever
  slow.connect("local", 6379);
  slow.write("SUBSCRIBE a\r\n");
  f.loop();
  slow.in->blocked = true;
  uint32_t start = millis();
  f.db.publish("a", "x");
  f.loop();
  CHECK(millis() - start < REDIS_WRITE_TIMEOUT + 500);
  CHECK(f.server.connectionCount() == 1);
}

TEST_CASE(client_commands) {
  Fixture f;
  MemoryClient net = f.newClient();
  RedisClient redis(net);
  CHECK(!redis.set("a", 1));
  CHECK_STR(redis.lastError(), "ERR not connected: call begin()");
  CHECK(redis.begin("local"));
  CHECK(redis.connected());
  CHECK(redis.ping());
  CHECK(redis.set("a", 1));
  CHECK(redis.get("a").toInt() == 1);
  CHECK(redis.get("nix").isNil());
  CHECK(redis.get("nix").toInt(-5) == -5);
  // number types
  redis.set("f", 0.1f);
  CHECK_STR(redis.get("f").str(), "0.1");
  redis.set("f", 21.75);
  CHECK(redis.get("f").toDouble() == 21.75);
  redis.set("f", (uint64_t)1 << 62);
  CHECK(redis.get("f").toInt() == (int64_t)1 << 62);
  redis.set(String("s"), std::string("a\0b", 3));
  CHECK(redis.get("s").str() == std::string("a\0b", 3));
  const uint8_t binary[] = {0, 255, 13, 10};
  redis.set("s", RedisArg(binary, 4));
  CHECK(redis.get("s").str() == std::string((const char*)binary, 4));
  redis.set("s", "");
  CHECK(redis.get("s").type() == RedisReply::Type::Bulk);
  CHECK(redis.get("s").str().empty());
  // keys
  CHECK(redis.set("t", "x", 100));
  CHECK(redis.ttl("t").toInt() == 100);
  CHECK(redis.persist("t"));
  CHECK(redis.expire("t", 10));
  CHECK(redis.exists("t"));
  CHECK_STR(redis.type("t").str(), "string");
  CHECK(redis.del("t").toInt() == 1);
  CHECK(!redis.exists("t"));
  CHECK(redis.keys("*").size() == 3);
  CHECK(redis.dbSize().toInt() == 3);
  CHECK(redis.incr("a").toInt() == 2);
  CHECK(redis.incrBy("a", 10).toInt() == 12);
  CHECK(redis.decr("a").toInt() == 11);
  CHECK(redis.append("a", "0").toInt() == 3);
  // hashes
  CHECK(redis.hset("h", "temp", 21.5).toInt() == 1);
  CHECK(redis.hget("h", "temp").toDouble() == 21.5);
  CHECK(redis.hincrBy("h", "n", 2).toInt() == 2);
  CHECK(redis.hexists("h", "n"));
  CHECK(redis.hlen("h").toInt() == 2);
  RedisReply all = redis.hgetAll("h");
  CHECK(all.size() == 4 && all[2].str() == "temp" && all[99].isNil());
  CHECK(redis.hdel("h", "n").toInt() == 1);
  // lists
  redis.rpush("l", 1);
  redis.rpush("l", 2);
  CHECK(redis.lpush("l", 0).toInt() == 3);
  int expected = 0;
  for (auto& item : redis.lrange("l", 0, -1)) CHECK(item.toInt() == expected++);
  CHECK(expected == 3);
  CHECK(redis.ltrim("l", 0, 1));
  CHECK(redis.llen("l").toInt() == 2);
  CHECK(redis.lpop("l").toInt() == 0);
  CHECK(redis.rpop("l").toInt() == 1);
  // sets
  CHECK(redis.sadd("set", "a").toInt() == 1);
  CHECK(redis.sismember("set", "a"));
  CHECK(redis.smembers("set").size() == 1);
  CHECK(redis.scard("set").toInt() == 1);
  CHECK(redis.srem("set", "a").toInt() == 1);
  redis.zadd("z", 1.5, "b");
  redis.zadd("z", 1, "a");
  CHECK_STR(redis.zrange("z", 0, 0)[0].str(), "a");
  CHECK(redis.zscore("z", "b").toDouble() == 1.5);
  CHECK(redis.zcard("z").toInt() == 2);
  CHECK(redis.zrem("z", "a").toInt() == 1);
  CHECK(redis.info().str().find("redis_version") != std::string::npos);
  // errors
  RedisReply error = redis.incr("h");
  CHECK(!error && error.isError());
  CHECK_STR(redis.lastError(), "WRONGTYPE Operation against a key holding the wrong kind of value");
  CHECK(redis.connected());
  // nested arrays
  redis.command("MULTI");
  redis.command("SET", "a", 1);
  redis.command("MGET", "a", "nix");
  RedisReply exec = redis.command("EXEC");
  CHECK(exec.size() == 2 && exec[1].size() == 2 && exec[1][1].isNil());
  CHECK(redis.flushDb());
  // big values
  std::string big(bigSize(20000), 'b');
  net.out->maxWrite = 100000;
  CHECK(redis.set("big", big));
  CHECK(redis.get("big").str() == big);
}

TEST_CASE(client_pipeline) {
  Fixture f;
  MemoryClient net = f.newClient();
  RedisClient redis(net);
  redis.begin(IPAddress(127, 0, 0, 1));
  for (int j = 0; j < 100; j++) CHECK(redis.send("RPUSH", "l", j));
  CHECK(redis.command("PING").isError());
  for (int j = 0; j < 100; j++) CHECK(redis.receive().toInt() == j + 1);
  CHECK(redis.receive().isError());
  CHECK(redis.ping());
}

TEST_CASE(client_password) {
  Fixture f;
  f.db.setPassword("secret");
  MemoryClient net = f.newClient();
  RedisClient redis(net);
  CHECK(redis.begin("local"));
  CHECK(!redis.ping());
  redis.setPassword("wrong");
  CHECK(!redis.begin("local"));
  CHECK(strstr(redis.lastError(), "WRONGPASS") == redis.lastError());
  redis.setPassword("secret");
  CHECK(redis.begin("local"));
  CHECK(redis.ping());
  redis.setPassword("secret", "default");
  CHECK(redis.begin("local"));
  CHECK(redis.ping());
}

TEST_CASE(client_subscribe) {
  Fixture f;
  MemoryClient net1 = f.newClient(), net2 = f.newClient();
  RedisClient sub(net1), redis(net2);
  sub.begin("local");
  redis.begin("local");
  std::string log;
  sub.onMessage([&](const std::string& channel, const std::string& msg) {
    log += channel + "=" + msg + ";";
  });
  CHECK(sub.subscribe("a"));
  CHECK(sub.psubscribe("b*"));
  CHECK(sub.subscriptions() == 2);
  CHECK(redis.publish("a", 1).toInt() == 1);
  CHECK(redis.publish("b1", 2).toInt() == 1);
  CHECK(redis.publish("c", 3).toInt() == 0);
  CHECK(sub.doLoop());
  CHECK_STR(log, "a=1;b1=2;");
  // messages which arrive before the confirmation
  redis.publish("a", 4);
  CHECK(sub.unsubscribe("a"));
  CHECK_STR(log, "a=1;b1=2;a=4;");
  CHECK(sub.punsubscribe("b*"));
  CHECK(sub.subscriptions() == 0);
  CHECK(sub.ping());
  sub.subscribe("a");
  f.server.end();
  CHECK(!sub.doLoop());
}

TEST_CASE(client_reconnect) {
  Fixture f;
  MemoryClient net = f.newClient();
  RedisClient redis(net);
  redis.begin("local");
  redis.set("a", 1);
  f.server.end();
  CHECK(!redis.connected());
  CHECK(redis.get("a").toInt() == 1);
  redis.end();
  CHECK(!redis.connected());
  CHECK(redis.get("a").isError());
  CHECK(!redis.begin("local", 1234));
  CHECK_STR(redis.lastError(), "ERR could not connect");
}

/// Sends a fixed reply to the client
static std::string replyOf(const std::string& data, bool close = false) {
  MemoryServer network(1);
  network.begin();
  MemoryClient net;
  RedisClient redis(net);
  redis.setTimeout(30);
  redis.begin("local", 1);
  MemoryClient peer = network.accept();
  peer.write(data);
  if (close) peer.out->closed = true;
  RedisReply reply = redis.command("PING");
  CHECK(!reply.isError() || !redis.connected());
  return reply.str();
}

TEST_CASE(client_invalid_replies) {
  CHECK_STR(replyOf("+PONG\r\n"), "PONG");
  CHECK_STR(replyOf(""), "ERR timeout");
  CHECK_STR(replyOf("+PON"), "ERR timeout");
  CHECK_STR(replyOf("$5\r\nab", true), "ERR connection closed");
  CHECK_STR(replyOf("*2\r\n+a\r\n", true), "ERR connection closed");
  CHECK_STR(replyOf("HTTP/1.1 400\r\n"), "ERR invalid reply");
  CHECK_STR(replyOf("\r\n"), "ERR invalid reply");
  CHECK_STR(replyOf("$x\r\n"), "ERR invalid reply");
  CHECK_STR(replyOf("$-2\r\n"), "ERR invalid reply");
  CHECK_STR(replyOf("$1\r\nabc\r\n"), "ERR invalid reply");
  CHECK_STR(replyOf("$99999999999\r\n"), "ERR reply is too big");
  CHECK_STR(replyOf("*99999999999\r\n"), "ERR reply is too big");
  std::string nested;
  for (int j = 0; j < 100; j++) nested += "*1\r\n";
  CHECK_STR(replyOf(nested), "ERR invalid reply");
}

TEST_CASE(local_connection) {
  RedisDatabase db;
  RedisLocalConnection local(db);
  RedisClient redis(local);
  CHECK(redis.begin("local"));
  CHECK(redis.set("a", 1));
  CHECK(redis.incr("a").toInt() == 2);
  CHECK(redis.command("QUIT").str() == "OK");
  CHECK(!redis.connected());
  CHECK(redis.get("a").toInt() == 2);
}

TEST_CASE(client_write_to_closed_connection) {
  MemoryServer network(1);
  network.begin();
  MemoryClient net;
  RedisClient redis(net);
  redis.begin("local", 1);
  network.accept().stop();
  // the data which is still available hides the disconnect
  net.in->data.push_back('+');
  uint32_t start = millis();
  CHECK(redis.send("PING"));
  net.in->data.clear();
  CHECK_STR(redis.receive().str(), "ERR write failed");
  CHECK(millis() - start < 500);
}

#ifndef TEST_FUZZ_COUNT
#define TEST_FUZZ_COUNT 200000
#endif

/// Random data must not crash the server
TEST_CASE(fuzz) {
  Fixture f;
  f.db.setMaxMemory(f.db.usedMemory() + 1000000);
  RedisLocalConnection local(f.db);
  local.connect("", 0);
  local.write("COMMAND LIST\r\n");
  std::vector<std::string> names;
  std::string list = readAll(local), name;
  for (char c : list) {
    if (c == '"' || c == '[' || c == ']' || c == ' ') {
      if (!name.empty() && name != "auth" && name != "config") names.push_back(name);
      name.clear();
    } else {
      name += c;
    }
  }
  CHECK(names.size() > 100);
  srand(1);
  const char* words[] = {"a", "b", "c", "l", "s", "z", "h", "0", "1", "-1", "2", "-5", "10", "1.5",
                         "(1", "inf", "-inf", "nan", "*", "[a-", "", "LIMIT", "COUNT", "MATCH", "EX",
                         "PX", "NX", "XX", "GT", "INCR", "BYSCORE", "REV", "WITHSCORES", "LEFT",
                         "RIGHT", "BEFORE", "9223372036854775807", "-9223372036854775808", "GET",
                         "PERSIST", "BIT", "REPLACE", "65536", "1e400"};
  const int wordCount = sizeof(words) / sizeof(words[0]);
  for (int j = 0; j < TEST_FUZZ_COUNT; j++) {
    std::string cmd;
    int args = rand() % 7;
    std::vector<std::string> parts = {names[rand() % names.size()]};
    for (int i = 0; i < args; i++) parts.push_back(words[rand() % wordCount]);
    cmd = "*" + std::to_string(parts.size()) + "\r\n";
    for (auto& p : parts) cmd += "$" + std::to_string(p.size()) + "\r\n" + p + "\r\n";
    bool corrupt = rand() % 20 == 0;
    if (corrupt) cmd[rand() % cmd.size()] = (char)(rand() % 256);
    if (!local.connected()) local.connect("", 0);
    local.write((const uint8_t*)cmd.data(), cmd.size());
    std::string reply = readAll(local);
    // each valid command provides well formed replies
    if (corrupt) {
      local.stop();
    } else if (reply.empty() || reply.find("<in") != std::string::npos) {
      CHECK(false);
      printf("%s -> %s\n", cmd.c_str(), reply.c_str());
      break;
    }
  }
}

int main() { return runTests(); }
