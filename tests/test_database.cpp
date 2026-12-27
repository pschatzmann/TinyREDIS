// Tests for all commands: the expected replies are the ones of the official
// server (see interop/compare.py)
#include "MemoryFileSystem.h"
#include "TestHarness.h"

#define WRONGTYPE \
  "(WRONGTYPE Operation against a key holding the wrong kind of value)"
#define NOT_INT "(ERR value is not an integer or out of range)"

/// All tests are executed with each mode
enum class Mode { Memory, Cached, FilesOnly };
static Mode mode = Mode::Memory;

struct Fixture {
  MemoryFileSystem fs;
  RedisFileStorage<MemoryFileSystem> storage{fs};
  std::unique_ptr<RedisDatabase> p_db{
      mode == Mode::Memory ? new RedisDatabase() : new RedisDatabase(storage)};
  RedisDatabase& db = *p_db;
  std::unique_ptr<TestSession> p_run;

  Fixture() {
    db.setCached(mode != Mode::FilesOnly);
    CHECK(db.begin());
    p_run.reset(new TestSession(db));
  }

  std::string run(const std::string& cmd) { return (*p_run)(cmd); }

  /// The files must provide the same data
  ~Fixture() {
    if (mode == Mode::Memory) return;
    db.setPassword("");
    std::string expected = dump(db);
    RedisDatabase copy(storage);
    CHECK(copy.begin());
    CHECK_STR(dump(copy), expected);
    CHECK(storage.invalidFiles() == 0);
    CHECK(fs.files.size() == copy.size());
  }
};

/// Access to the internals
struct TestDatabase : public RedisDatabase {
  uint64_t timeAfter(uint32_t last) {
    lastMillis = last;
    return clock();
  }
};

TEST_CASE(general) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("PING"), "PONG");
  CHECK_STR(run("ping hello"), "\"hello\"");
  CHECK_STR(run("PING a b"), "(ERR wrong number of arguments for 'ping' command)");
  CHECK_STR(run("ECHO a"), "\"a\"");
  CHECK_STR(run("GET"), "(ERR wrong number of arguments for 'get' command)");
  CHECK_STR(run("Foo a b"), "(ERR unknown command 'Foo', with args beginning with: 'a' 'b' )");
  CHECK_STR(run("Foo"), "(ERR unknown command 'Foo')");
  CHECK_STR(run("SELECT 0"), "OK");
  CHECK_STR(run("SELECT 1"), "(ERR DB index is out of range)");
  CHECK_STR(run("CLIENT GETNAME"), "nil");
  CHECK_STR(run("CLIENT SETNAME me"), "OK");
  CHECK_STR(run("CLIENT GETNAME"), "\"me\"");
  CHECK_STR(run("CLIENT SETNAME 'a b'"), "(ERR Client names cannot contain spaces, newlines or special characters.)");
  CHECK_STR(run("CLIENT ID"), "1");
  CHECK_STR(run("CLIENT SETINFO lib-name x"), "OK");
  CHECK(run("CLIENT LIST").find("name=me") != std::string::npos);
  CHECK(run("CLIENT INFO").find("id=1 ") != std::string::npos);
  CHECK(run("CLIENT XX").find("(ERR unknown subcommand 'XX'") == 0);
  CHECK(run("HELLO 2 SETNAME you").find("[\"server\" \"redis\"") == 0);
  CHECK_STR(run("CLIENT GETNAME"), "\"you\"");
  CHECK_STR(run("HELLO 3"), "(NOPROTO unsupported protocol version)");
  CHECK_STR(run("HELLO 2 XX"), "(ERR Syntax error in HELLO option 'XX')");
  CHECK_STR(run("COMMAND INFO get nix"), "[[\"get\" 2 [readonly] 1 1 1] nil]");
  CHECK_STR(run("COMMAND DOCS get"), "[]");
  CHECK(run("COMMAND").find("[\"set\" -3 [write denyoom] 1 1 1]") != std::string::npos);
  CHECK(run("COMMAND LIST").find("\"zadd\"") != std::string::npos);
  CHECK(atoi(run("COMMAND COUNT").c_str()) > 100);
  CHECK_STR(run("CONFIG GET maxmemory"), "[\"maxmemory\" \"" + std::to_string(REDIS_MAX_MEMORY) + "\"]");
  CHECK_STR(run("CONFIG GET save APPEND*"), "[\"appendonly\" \"no\" \"save\" \"\"]");
  CHECK_STR(run("CONFIG GET nix"), "[]");
  CHECK_STR(run("CONFIG SET nix 1"), "(ERR Unknown option or number of arguments for CONFIG SET - 'nix')");
  CHECK(run("CONFIG SET maxmemory -1").find("(ERR CONFIG SET failed") == 0);
  CHECK_STR(run("CONFIG RESETSTAT"), "OK");
  CHECK_STR(run("SET a 1"), "OK");
  CHECK(run("INFO").find("db0:keys=1,expires=0") != std::string::npos);
  CHECK(run("INFO memory").find("used_memory:") != std::string::npos);
  CHECK(run("INFO memory").find("role:") == std::string::npos);
  CHECK_STR(run("DBSIZE"), "1");
  CHECK_STR(run("FLUSHALL xx"), "(ERR syntax error)");
  CHECK_STR(run("FLUSHALL"), "OK");
  CHECK_STR(run("DBSIZE"), "0");
  CHECK_STR(run("RESET"), "RESET");
  CHECK_STR(run("CLIENT GETNAME"), "nil");
  CHECK_STR(run("QUIT"), "OK");
  CHECK(!f.p_run->connection.connected());
}

TEST_CASE(strings) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("GET a"), "nil");
  CHECK_STR(run("SET a 1"), "OK");
  CHECK_STR(run("GET a"), "\"1\"");
  CHECK_STR(run("SET a 2 NX"), "nil");
  CHECK_STR(run("SET b 2 XX"), "nil");
  CHECK_STR(run("SET a 3 XX GET"), "\"1\"");
  CHECK_STR(run("SET a 4 NX GET"), "\"3\"");
  CHECK_STR(run("SET a 4 NX XX"), "(ERR syntax error)");
  CHECK_STR(run("SET a 4 EX"), "(ERR syntax error)");
  CHECK_STR(run("SET a 4 EX 1 PX 1"), "(ERR syntax error)");
  CHECK_STR(run("SET a 4 EX 1 KEEPTTL"), "(ERR syntax error)");
  CHECK_STR(run("SET a 4 EX 0"), "(ERR invalid expire time in 'set' command)");
  CHECK_STR(run("SET a 4 EX x"), NOT_INT);
  CHECK_STR(run("SET a 4 EX 9223372036854775807"), "(ERR invalid expire time in 'set' command)");
  CHECK_STR(run("GET a"), "\"3\"");
  CHECK_STR(run("SETNX a 1"), "0");
  CHECK_STR(run("SETNX n 1"), "1");
  CHECK_STR(run("GETSET a 5"), "\"3\"");
  CHECK_STR(run("GETDEL a"), "\"5\"");
  CHECK_STR(run("GETDEL a"), "nil");
  CHECK_STR(run("MSET a 1 b 2"), "OK");
  CHECK_STR(run("MSET a 1 b"), "(ERR wrong number of arguments for 'mset' command)");
  CHECK_STR(run("MGET a b c"), "[\"1\" \"2\" nil]");
  CHECK_STR(run("MSETNX b 3 c 3"), "0");
  CHECK_STR(run("MSETNX c 3 d 4"), "1");
  CHECK_STR(run("APPEND s Hello"), "5");
  CHECK_STR(run("APPEND s ' World'"), "11");
  CHECK_STR(run("STRLEN s"), "11");
  CHECK_STR(run("STRLEN nix"), "0");
  CHECK_STR(run("GETRANGE s 0 4"), "\"Hello\"");
  CHECK_STR(run("GETRANGE s -5 -1"), "\"World\"");
  CHECK_STR(run("GETRANGE s 5 2"), "\"\"");
  CHECK_STR(run("GETRANGE s 0 100"), "\"Hello World\"");
  CHECK_STR(run("GETRANGE nix 0 1"), "\"\"");
  CHECK_STR(run("SETRANGE s 6 Redis"), "11");
  CHECK_STR(run("GET s"), "\"Hello Redis\"");
  CHECK_STR(run("SETRANGE nix 5 ''"), "0");
  CHECK_STR(run("EXISTS nix"), "0");
  CHECK_STR(run("SETRANGE s -1 a"), "(ERR offset is out of range)");
  CHECK_STR(run("SETRANGE s 999999999 a"), "(ERR string exceeds maximum allowed size (proto-max-bulk-len))");
  CHECK_STR(run("SETRANGE pad 2 a"), "3");
  CHECK(run("GET pad") == std::string("\"\0\0a\"", 5));
  run("LPUSH l 1");
  for (const char* cmd : {"GET l", "GETSET l 1", "APPEND l a", "INCR l", "STRLEN l",
                          "SET l 1 GET", "GETDEL l", "SETRANGE l 0 a", "SETBIT l 0 1",
                          "INCRBYFLOAT l 1", "GETEX l", "BITCOUNT l"}) {
    CHECK_STR(run(cmd), WRONGTYPE);
  }
  CHECK_STR(run("MGET l"), "[nil]");
  CHECK_STR(run("SET l 1"), "OK");
}

TEST_CASE(counters) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("INCR i"), "1");
  CHECK_STR(run("INCRBY i 10"), "11");
  CHECK_STR(run("DECR i"), "10");
  CHECK_STR(run("DECRBY i 20"), "-10");
  CHECK_STR(run("INCRBY i x"), NOT_INT);
  CHECK_STR(run("DECRBY i -9223372036854775808"), "(ERR decrement would overflow)");
  run("SET i 9223372036854775807");
  CHECK_STR(run("INCR i"), "(ERR increment or decrement would overflow)");
  run("SET i abc");
  CHECK_STR(run("INCR i"), NOT_INT);
  CHECK_STR(run("INCRBYFLOAT i 1"), "(ERR value is not a valid float)");
  CHECK_STR(run("INCRBYFLOAT f 10.5"), "\"10.5\"");
  CHECK_STR(run("INCRBYFLOAT f 0.1"), "\"10.6\"");
  CHECK_STR(run("INCRBYFLOAT f -5"), "\"5.6\"");
  CHECK_STR(run("INCRBYFLOAT f 5e3"), "\"5005.6\"");
  CHECK_STR(run("INCRBYFLOAT f inf"), "(ERR increment would produce NaN or Infinity)");
}

TEST_CASE(bits) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("SETBIT b 7 1"), "0");
  CHECK_STR(run("SETBIT b 7 1"), "1");
  CHECK_STR(run("GET b"), "\"\x01\"");
  CHECK_STR(run("GETBIT b 7"), "1");
  CHECK_STR(run("GETBIT b 6"), "0");
  CHECK_STR(run("GETBIT b 700"), "0");
  CHECK_STR(run("SETBIT b 7 0"), "1");
  CHECK_STR(run("SETBIT b -1 0"), "(ERR bit offset is not an integer or out of range)");
  CHECK_STR(run("SETBIT b 4294967295 1"), "(ERR bit offset is not an integer or out of range)");
  CHECK_STR(run("SETBIT b 0 2"), "(ERR bit is not an integer or out of range)");
  run("SET s foobar");
  CHECK_STR(run("BITCOUNT s"), "26");
  CHECK_STR(run("BITCOUNT s 1 1"), "6");
  CHECK_STR(run("BITCOUNT s 5 30 BIT"), "17");
  CHECK_STR(run("BITCOUNT s 1"), "(ERR syntax error)");
  CHECK_STR(run("BITCOUNT nix"), "0");
}

TEST_CASE(keys) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  run("MSET a 1 b 2 key:1 x key:2 y");
  CHECK_STR(run("EXISTS a a b nix"), "3");
  CHECK_STR(run("TYPE a"), "string");
  CHECK_STR(run("TYPE nix"), "none");
  std::string keys = run("KEYS key:?");
  CHECK(keys == "[\"key:1\" \"key:2\"]" || keys == "[\"key:2\" \"key:1\"]");
  CHECK_STR(run("KEYS nix*"), "[]");
  CHECK_STR(run("DEL a a nix"), "1");
  CHECK_STR(run("UNLINK b"), "1");
  CHECK_STR(run("RENAME nix x"), "(ERR no such key)");
  CHECK_STR(run("RENAME key:1 key:3"), "OK");
  CHECK_STR(run("GET key:3"), "\"x\"");
  CHECK_STR(run("RENAME key:3 key:3"), "OK");
  CHECK_STR(run("GET key:3"), "\"x\"");
  CHECK_STR(run("RENAMENX key:3 key:2"), "0");
  CHECK_STR(run("RENAMENX key:3 key:4"), "1");
  CHECK_STR(run("RENAME key:4 key:2"), "OK");
  CHECK_STR(run("GET key:2"), "\"x\"");
  CHECK_STR(run("DBSIZE"), "1");
  CHECK_STR(run("RANDOMKEY"), "\"key:2\"");
  CHECK_STR(run("COPY key:2 c"), "1");
  CHECK_STR(run("COPY key:2 c"), "0");
  run("SET key:2 new");
  CHECK_STR(run("GET c"), "\"x\"");
  CHECK_STR(run("COPY key:2 c REPLACE"), "1");
  CHECK_STR(run("GET c"), "\"new\"");
  CHECK_STR(run("COPY c c"), "(ERR source and destination objects are the same)");
  run("FLUSHDB");
  CHECK_STR(run("RANDOMKEY"), "nil");
  for (const char* cmd : {"RPUSH l 1 2", "HSET h a 1", "SADD s 1", "ZADD z 1 a"}) run(cmd);
  for (const char* key : {"l", "h", "s", "z"}) {
    CHECK_STR(run(std::string("COPY ") + key + " " + key + "2"), "1");
    CHECK_STR(run(std::string("TYPE ") + key + "2"), run(std::string("TYPE ") + key));
  }
  CHECK_STR(run("TYPE l"), "list");
  CHECK_STR(run("TYPE h"), "hash");
  CHECK_STR(run("TYPE s"), "set");
  CHECK_STR(run("TYPE z"), "zset");
  CHECK_STR(run("LRANGE l2 0 -1"), "[\"1\" \"2\"]");
}

TEST_CASE(expiration) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("TTL a"), "-2");
  run("SET a 1");
  CHECK_STR(run("TTL a"), "-1");
  CHECK_STR(run("EXPIRE a 100"), "1");
  CHECK_STR(run("EXPIRE nix 100"), "0");
  CHECK_STR(run("TTL a"), "100");
  int pttl = atoi(run("PTTL a").c_str());
  CHECK(pttl > 99000 && pttl <= 100000);
  CHECK_STR(run("EXPIRE a 200 NX"), "0");
  CHECK_STR(run("EXPIRE a 50 GT"), "0");
  CHECK_STR(run("EXPIRE a 200 GT"), "1");
  CHECK_STR(run("EXPIRE a 300 LT"), "0");
  CHECK_STR(run("EXPIRE a 100 LT"), "1");
  CHECK_STR(run("EXPIRE a 100 GT LT"), "(ERR GT and LT options at the same time are not compatible)");
  CHECK_STR(run("EXPIRE a 100 NX XX"), "(ERR NX and XX, GT or LT options at the same time are not compatible)");
  CHECK_STR(run("EXPIRE a 100 AA"), "(ERR Unsupported option AA)");
  CHECK_STR(run("EXPIRE a 9223372036854775807"), "(ERR invalid expire time in 'expire' command)");
  CHECK_STR(run("PERSIST a"), "1");
  CHECK_STR(run("PERSIST a"), "0");
  CHECK_STR(run("EXPIRE a 100 XX"), "0");
  CHECK_STR(run("EXPIRE a 100 GT"), "0");
  CHECK_STR(run("EXPIRE a 100 LT"), "1");
  // the TTL is kept by updates, but not by SET
  run("INCR a");
  CHECK_STR(run("TTL a"), "100");
  run("SET a 1 KEEPTTL");
  CHECK_STR(run("TTL a"), "100");
  run("RENAME a b");
  CHECK_STR(run("TTL b"), "100");
  run("SET b 1");
  CHECK_STR(run("TTL b"), "-1");
  CHECK_STR(run("SETEX a 100 1"), "OK");
  CHECK_STR(run("TTL a"), "100");
  CHECK_STR(run("SETEX a 0 1"), "(ERR invalid expire time in 'setex' command)");
  CHECK_STR(run("GETEX a PERSIST"), "\"1\"");
  CHECK_STR(run("TTL a"), "-1");
  CHECK_STR(run("GETEX a EX 10"), "\"1\"");
  CHECK_STR(run("GETEX a"), "\"1\"");
  CHECK_STR(run("TTL a"), "10");
  CHECK_STR(run("GETEX a FOO"), "(ERR syntax error)");
  // dates
  CHECK_STR(run("EXPIREAT a 9999999999"), "1");
  CHECK(atoll(run("EXPIRETIME a").c_str()) == 9999999999LL);
  CHECK(llabs(atoll(run("PEXPIRETIME a").c_str()) - 9999999999000LL) < 1000);
  CHECK_STR(run("EXPIREAT a 1"), "1");
  CHECK_STR(run("EXISTS a"), "0");
  run("SET a 1 EXAT 1");
  CHECK_STR(run("EXISTS a"), "0");
  run("SET a 1");
  CHECK_STR(run("EXPIRE a -1"), "1");
  CHECK_STR(run("EXISTS a"), "0");
  // real expiration
  run("SET a 1 PX 30");
  run("PSETEX b 30 1");
  run("RPUSH l 1");
  run("PEXPIRE l 30");
  run("SET c 1");
  CHECK_STR(run("EXISTS a b l c"), "4");
  delay(40);
  CHECK_STR(run("KEYS *"), "[\"c\"]");
  CHECK_STR(run("GET a"), "nil");
  CHECK_STR(run("SETNX b 2"), "1");
  CHECK_STR(run("TTL b"), "-1");
  CHECK_STR(run("SADD l 1"), "1");
}

TEST_CASE(expired_keys_are_deleted) {
  Fixture f;
  for (int j = 0; j < 100; j++) {
    f.run("SET key" + std::to_string(j) + " 1" + (j % 2 ? " PX 1" : ""));
  }
  CHECK(f.db.size() == 100);
  uint32_t start = millis();
  while (f.db.size() > 50 && millis() - start < 3000) {
    f.db.doLoop();
    delay(5);
  }
  CHECK(f.db.size() == 50);
}

TEST_CASE(time) {
  Fixture f;
  f.db.setTime(1700000000);
  CHECK(f.run("TIME").find("[\"1700000000\"") == 0);
  f.run("SET a 1");
  f.run("EXPIREAT a 1700000100");
  CHECK_STR(f.run("TTL a"), "100");
  f.run("DEL a");  // is expired for the actual time
  // millis() overflows after 49 days
  TestDatabase db;
  uint64_t t1 = db.timeAfter(0);
  uint64_t t2 = db.timeAfter(0xFFFFFFFF);
  CHECK(t1 < 0xFFFFFFFF);
  CHECK(t2 > 0xFFFFFFFF);
}

TEST_CASE(scan) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("SCAN 0"), "[\"0\" []]");
  for (int j = 0; j < 200; j++) run("SET key" + std::to_string(j) + " 1");
  run("LPUSH list 1");
  // keys which are added and deleted during the scan have no impact
  RedisLocalConnection connection(f.db);
  RedisClient client(connection);
  CHECK(client.begin("local"));
  std::set<std::string> found;
  std::string cursor = "0";
  int count = 0;
  do {
    RedisReply reply = client.command("SCAN", cursor, "COUNT", 7);
    CHECK(reply.size() == 2);
    cursor = reply[0].str();
    for (auto& key : reply[1]) CHECK(found.insert(key.str()).second);
    run("SET new" + std::to_string(count) + " 1");
    run("DEL new" + std::to_string(count - 1));
    count++;
  } while (cursor != "0" && count < 1000);
  CHECK(count > 20 && count < 60);
  for (int j = 0; j < 200; j++) {
    CHECK(found.count("key" + std::to_string(j)) == 1);
  }
  CHECK_STR(run("SCAN 0 MATCH li* COUNT 1000"), "[\"0\" [\"list\"]]");
  CHECK_STR(run("SCAN 0 TYPE list COUNT 1000"), "[\"0\" [\"list\"]]");
  CHECK_STR(run("SCAN x"), "(ERR invalid cursor)");
  CHECK_STR(run("SCAN 0 COUNT 0"), "(ERR syntax error)");
  CHECK_STR(run("SCAN 99999999999"), "[\"0\" []]");
}

TEST_CASE(hashes) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("HSET h a 1 b 2"), "2");
  CHECK_STR(run("HSET h a 3 c 4"), "1");
  CHECK_STR(run("HSET h a"), "(ERR wrong number of arguments for 'hset' command)");
  CHECK_STR(run("HSET h a 1 b"), "(ERR wrong number of arguments for 'hset' command)");
  CHECK_STR(run("HMSET h d 5"), "OK");
  CHECK_STR(run("HGET h a"), "\"3\"");
  CHECK_STR(run("HGET h x"), "nil");
  CHECK_STR(run("HGET nix x"), "nil");
  CHECK_STR(run("HMGET h a x b"), "[\"3\" nil \"2\"]");
  CHECK_STR(run("HMGET nix a"), "[nil]");
  CHECK_STR(run("HGETALL h"), "[\"a\" \"3\" \"b\" \"2\" \"c\" \"4\" \"d\" \"5\"]");
  CHECK_STR(run("HGETALL nix"), "[]");
  CHECK_STR(run("HKEYS h"), "[\"a\" \"b\" \"c\" \"d\"]");
  CHECK_STR(run("HVALS h"), "[\"3\" \"2\" \"4\" \"5\"]");
  CHECK_STR(run("HLEN h"), "4");
  CHECK_STR(run("HSTRLEN h a"), "1");
  CHECK_STR(run("HEXISTS h a"), "1");
  CHECK_STR(run("HEXISTS h x"), "0");
  CHECK_STR(run("HSETNX h a 9"), "0");
  CHECK_STR(run("HSETNX h e 9"), "1");
  CHECK_STR(run("HDEL h a b x"), "2");
  CHECK_STR(run("HINCRBY h e 1"), "10");
  CHECK_STR(run("HINCRBY h n -5"), "-5");
  CHECK_STR(run("HINCRBYFLOAT h e 0.5"), "\"10.5\"");
  CHECK_STR(run("HINCRBY h e 1"), "(ERR hash value is not an integer)");
  run("HSET h t text");
  CHECK_STR(run("HINCRBYFLOAT h t 1"), "(ERR hash value is not a float)");
  CHECK_STR(run("HSCAN h 0 MATCH [ct]"), "[\"0\" [\"c\" \"4\" \"t\" \"text\"]]");
  CHECK_STR(run("HSCAN h 0 MATCH c NOVALUES"), "[\"0\" [\"c\"]]");
  CHECK_STR(run("HSCAN nix 0"), "[\"0\" []]");
  CHECK_STR(run("HDEL h c d e n t"), "5");
  CHECK_STR(run("EXISTS h"), "0");
  run("SET s 1");
  for (const char* cmd : {"HSET s a 1", "HGET s a", "HGETALL s", "HDEL s a", "HLEN s",
                          "HINCRBY s a 1", "HSCAN s 0", "HMGET s a"}) {
    CHECK_STR(run(cmd), WRONGTYPE);
  }
}

TEST_CASE(lists) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("RPUSH l b c"), "2");
  CHECK_STR(run("LPUSH l a z"), "4");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"z\" \"a\" \"b\" \"c\"]");
  CHECK_STR(run("LRANGE l -2 100"), "[\"b\" \"c\"]");
  CHECK_STR(run("LRANGE l 1 2"), "[\"a\" \"b\"]");
  CHECK_STR(run("LRANGE l 3 1"), "[]");
  CHECK_STR(run("LRANGE nix 0 -1"), "[]");
  CHECK_STR(run("LPUSHX nix a"), "0");
  CHECK_STR(run("RPUSHX l d"), "5");
  CHECK_STR(run("LLEN l"), "5");
  CHECK_STR(run("LINDEX l 0"), "\"z\"");
  CHECK_STR(run("LINDEX l -1"), "\"d\"");
  CHECK_STR(run("LINDEX l 3"), "\"c\"");
  CHECK_STR(run("LINDEX l 5"), "nil");
  CHECK_STR(run("LSET l 1 A"), "OK");
  CHECK_STR(run("LSET l 9 A"), "(ERR index out of range)");
  CHECK_STR(run("LSET nix 0 A"), "(ERR no such key)");
  CHECK_STR(run("LPOP l"), "\"z\"");
  CHECK_STR(run("RPOP l 2"), "[\"d\" \"c\"]");
  CHECK_STR(run("LPOP l 0"), "[]");
  CHECK_STR(run("LPOP l -1"), "(ERR value is out of range, must be positive)");
  CHECK_STR(run("LPOP nix"), "nil");
  CHECK_STR(run("LPOP nix 1"), "nil");
  CHECK_STR(run("LINSERT l BEFORE b x"), "3");
  CHECK_STR(run("LINSERT l AFTER b y"), "4");
  CHECK_STR(run("LINSERT l AFTER nix y"), "-1");
  CHECK_STR(run("LINSERT nix AFTER b y"), "0");
  CHECK_STR(run("LINSERT l XX b y"), "(ERR syntax error)");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"A\" \"x\" \"b\" \"y\"]");
  CHECK_STR(run("LTRIM l 1 -2"), "OK");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"x\" \"b\"]");
  CHECK_STR(run("LTRIM l 5 6"), "OK");
  CHECK_STR(run("EXISTS l"), "0");
  run("RPUSH l a b a c a");
  CHECK_STR(run("LREM l -2 a"), "2");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"a\" \"b\" \"c\"]");
  run("RPUSH l a");
  CHECK_STR(run("LREM l 1 a"), "1");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"b\" \"c\" \"a\"]");
  CHECK_STR(run("RPOPLPUSH l m"), "\"a\"");
  CHECK_STR(run("LMOVE l l LEFT RIGHT"), "\"b\"");
  CHECK_STR(run("LRANGE l 0 -1"), "[\"c\" \"b\"]");
  CHECK_STR(run("LMOVE l m LEFT LEFT"), "\"c\"");
  CHECK_STR(run("LMOVE l m UP LEFT"), "(ERR syntax error)");
  CHECK_STR(run("LRANGE m 0 -1"), "[\"c\" \"a\"]");
  CHECK_STR(run("LREM l 0 b"), "1");
  CHECK_STR(run("EXISTS l"), "0");
  CHECK_STR(run("LMOVE l m LEFT LEFT"), "nil");
  CHECK_STR(run("LPOP m 10"), "[\"c\" \"a\"]");
  CHECK_STR(run("EXISTS m"), "0");
  run("SET s 1");
  run("RPUSH l a");
  for (const char* cmd : {"LPUSH s a", "LPOP s", "LLEN s", "LRANGE s 0 1", "LMOVE l s LEFT LEFT",
                          "LTRIM s 0 1", "LINDEX s 0", "LREM s 0 a"}) {
    CHECK_STR(run(cmd), WRONGTYPE);
  }
  CHECK_STR(run("LLEN l"), "1");
}

TEST_CASE(sets) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("SADD s a b b c"), "3");
  CHECK_STR(run("SADD s a"), "0");
  CHECK_STR(run("SMEMBERS s"), "[\"a\" \"b\" \"c\"]");
  CHECK_STR(run("SMEMBERS nix"), "[]");
  CHECK_STR(run("SCARD s"), "3");
  CHECK_STR(run("SISMEMBER s a"), "1");
  CHECK_STR(run("SMISMEMBER s a x"), "[1 0]");
  CHECK_STR(run("SREM s a x"), "1");
  run("SADD t b x y");
  CHECK_STR(run("SINTER s t"), "[\"b\"]");
  CHECK_STR(run("SUNION s t nix"), "[\"b\" \"c\" \"x\" \"y\"]");
  CHECK_STR(run("SDIFF t s"), "[\"x\" \"y\"]");
  CHECK_STR(run("SINTER s nix"), "[]");
  CHECK_STR(run("SUNIONSTORE u s t"), "4");
  CHECK_STR(run("SINTERSTORE u s u"), "2");
  CHECK_STR(run("SMEMBERS u"), "[\"b\" \"c\"]");
  CHECK_STR(run("SDIFFSTORE u s s"), "0");
  CHECK_STR(run("EXISTS u"), "0");
  CHECK_STR(run("SMOVE s t c"), "1");
  CHECK_STR(run("SMOVE s t c"), "0");
  CHECK_STR(run("SMEMBERS t"), "[\"b\" \"c\" \"x\" \"y\"]");
  CHECK_STR(run("SMOVE s n b"), "1");
  CHECK_STR(run("EXISTS s"), "0");
  CHECK_STR(run("SSCAN t 0 MATCH [xy]"), "[\"0\" [\"x\" \"y\"]]");
  for (int j = 0; j < 50; j++) {
    std::string three = run("SRANDMEMBER t 3");
    CHECK(three.size() == 13);  // 3 different members
    CHECK(three[2] != three[6] && three[6] != three[10]);
  }
  CHECK_STR(run("SRANDMEMBER t 10"), "[\"b\" \"c\" \"x\" \"y\"]");
  CHECK(run("SRANDMEMBER t -10").size() == 41);
  CHECK(run("SRANDMEMBER t").size() == 3);
  CHECK_STR(run("SRANDMEMBER t -9223372036854775808"), "(ERR value is out of range)");
  CHECK(run("SPOP t").size() == 3);
  CHECK(run("SPOP t 2").size() == 9);
  CHECK_STR(run("SCARD t"), "1");
  CHECK(run("SPOP t 5").size() == 5);
  CHECK_STR(run("SPOP t 5"), "[]");
  CHECK_STR(run("SPOP t"), "nil");
  CHECK_STR(run("SPOP t -1"), "(ERR value is out of range, must be positive)");
  CHECK_STR(run("EXISTS t"), "0");
  run("SET x 1");
  for (const char* cmd : {"SADD x a", "SREM x a", "SMEMBERS x", "SINTER n x", "SPOP x"}) {
    CHECK_STR(run(cmd), WRONGTYPE);
  }
}

TEST_CASE(sorted_sets) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK_STR(run("ZADD z 1 a 2 b 3 c"), "3");
  CHECK_STR(run("ZADD z 1.5 a"), "0");
  CHECK_STR(run("ZADD z CH 1 a 4 d"), "2");
  CHECK_STR(run("ZADD z NX 9 a"), "0");
  CHECK_STR(run("ZADD z XX 9 x"), "0");
  CHECK_STR(run("ZADD z GT CH 0 a"), "0");
  CHECK_STR(run("ZADD z LT CH 0 a"), "1");
  CHECK_STR(run("ZADD z INCR 1 a"), "\"1\"");
  CHECK_STR(run("ZADD z NX INCR 1 a"), "nil");
  CHECK_STR(run("ZADD z NX XX 1 a"), "(ERR XX and NX options at the same time are not compatible)");
  CHECK_STR(run("ZADD z NX GT 1 a"), "(ERR GT, LT, and/or NX options at the same time are not compatible)");
  CHECK_STR(run("ZADD z INCR 1 a 2 b"), "(ERR INCR option supports a single increment-element pair)");
  CHECK_STR(run("ZADD z 1 n x m"), "(ERR value is not a valid float)");
  CHECK_STR(run("ZADD z 1 a 2"), "(ERR syntax error)");
  CHECK_STR(run("ZCARD z"), "4");
  CHECK_STR(run("ZSCORE z a"), "\"1\"");
  CHECK_STR(run("ZSCORE z x"), "nil");
  CHECK_STR(run("ZMSCORE z a x"), "[\"1\" nil]");
  CHECK_STR(run("ZINCRBY z 0.5 b"), "\"2.5\"");
  CHECK_STR(run("ZRANK z c"), "2");
  CHECK_STR(run("ZREVRANK z c"), "1");
  CHECK_STR(run("ZRANK z x"), "nil");
  CHECK_STR(run("ZRANGE z 0 -1"), "[\"a\" \"b\" \"c\" \"d\"]");
  CHECK_STR(run("ZRANGE z 0 1 WITHSCORES"), "[\"a\" \"1\" \"b\" \"2.5\"]");
  CHECK_STR(run("ZRANGE z 0 1 REV"), "[\"d\" \"c\"]");
  CHECK_STR(run("ZREVRANGE z 0 1"), "[\"d\" \"c\"]");
  CHECK_STR(run("ZRANGE z 5 6"), "[]");
  CHECK_STR(run("ZRANGE z 0 1 LIMIT 0 1"), "(ERR syntax error, LIMIT is only supported in combination with either BYSCORE or BYLEX)");
  CHECK_STR(run("ZRANGEBYSCORE z 1 3"), "[\"a\" \"b\" \"c\"]");
  CHECK_STR(run("ZRANGEBYSCORE z (1 (3"), "[\"b\"]");
  CHECK_STR(run("ZRANGEBYSCORE z -inf +inf LIMIT 1 2"), "[\"b\" \"c\"]");
  CHECK_STR(run("ZRANGEBYSCORE z -inf +inf LIMIT 9 2"), "[]");
  CHECK_STR(run("ZRANGEBYSCORE z a b"), "(ERR min or max is not a float)");
  CHECK_STR(run("ZREVRANGEBYSCORE z 3 1 LIMIT 0 2"), "[\"c\" \"b\"]");
  CHECK_STR(run("ZRANGE z 3 (1 BYSCORE REV WITHSCORES"), "[\"c\" \"3\" \"b\" \"2.5\"]");
  CHECK_STR(run("ZRANGE z 3 1 BYSCORE"), "[]");
  CHECK_STR(run("ZCOUNT z 1 (4"), "3");
  CHECK_STR(run("ZCOUNT nix 1 4"), "0");
  CHECK_STR(run("ZREM z a x"), "1");
  CHECK_STR(run("ZPOPMIN z"), "[\"b\" \"2.5\"]");
  CHECK_STR(run("ZPOPMAX z 1"), "[\"d\" \"4\"]");
  CHECK_STR(run("ZPOPMAX z 9"), "[\"c\" \"3\"]");
  CHECK_STR(run("EXISTS z"), "0");
  CHECK_STR(run("ZPOPMIN z"), "[]");
  // members with the same score are sorted by name
  run("ZADD z 1 c 1 a 1 b 2 d 3 e");
  CHECK_STR(run("ZRANGE z 0 -1"), "[\"a\" \"b\" \"c\" \"d\" \"e\"]");
  CHECK_STR(run("ZSCAN z 0 MATCH [de]"), "[\"0\" [\"d\" \"2\" \"e\" \"3\"]]");
  CHECK_STR(run("ZREMRANGEBYRANK z 0 1"), "2");
  CHECK_STR(run("ZREMRANGEBYSCORE z (1 2"), "1");
  CHECK_STR(run("ZRANGE z 0 -1"), "[\"c\" \"e\"]");
  run("ZADD z inf i");
  CHECK_STR(run("ZINCRBY z -inf i"), "(ERR resulting score is not a number (NaN))");
  CHECK_STR(run("ZREMRANGEBYSCORE z -inf inf"), "3");
  CHECK_STR(run("EXISTS z"), "0");
  run("SET x 1");
  for (const char* cmd : {"ZADD x 1 a", "ZRANGE x 0 1", "ZSCORE x a", "ZCARD x", "ZPOPMIN x"}) {
    CHECK_STR(run(cmd), WRONGTYPE);
  }
}

TEST_CASE(transactions) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  TestSession other(f.db);
  CHECK_STR(run("EXEC"), "(ERR EXEC without MULTI)");
  CHECK_STR(run("DISCARD"), "(ERR DISCARD without MULTI)");
  CHECK_STR(run("MULTI"), "OK");
  CHECK_STR(run("SET a 1"), "QUEUED");
  CHECK_STR(run("INCR a"), "QUEUED");
  CHECK_STR(run("LPUSH a 1"), "QUEUED");
  CHECK_STR(run("GET a"), "QUEUED");
  CHECK_STR(other("GET a"), "nil");
  CHECK_STR(run("EXEC"), "[OK 2 " WRONGTYPE " \"2\"]");
  run("MULTI");
  run("SET a 5");
  CHECK_STR(run("DISCARD"), "OK");
  CHECK_STR(run("GET a"), "\"2\"");
  // errors when queuing
  run("MULTI");
  run("SET a 5");
  CHECK(run("NIX").find("(ERR unknown command") == 0);
  CHECK_STR(run("EXEC"), "(EXECABORT Transaction discarded because of previous errors.)");
  CHECK_STR(run("GET a"), "\"2\"");
  run("MULTI");
  CHECK_STR(run("MULTI"), "(ERR MULTI calls can not be nested)");
  CHECK_STR(run("WATCH a"), "(ERR WATCH inside MULTI is not allowed)");
  CHECK_STR(run("EXEC"), "[]");
  run("MULTI");
  CHECK_STR(run("SUBSCRIBE a"), "(ERR Command not allowed inside a transaction)");
  run("DISCARD");
}

TEST_CASE(watch) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  TestSession other(f.db);
  auto transaction = [&](const char* change) {
    run("WATCH a l");
    other(change);
    run("MULTI");
    run("PING");
    return run("EXEC");
  };
  run("SET a 1");
  CHECK_STR(transaction("GET a"), "[PONG]");
  CHECK_STR(transaction("SET b 1"), "[PONG]");
  CHECK_STR(transaction("SET a 1"), "nil");
  CHECK_STR(transaction("LPUSH l 1"), "nil");
  CHECK_STR(transaction("LPOP l"), "nil");
  CHECK_STR(transaction("SADD l 1"), "nil");
  CHECK_STR(transaction("SREM l x"), "[PONG]");
  CHECK_STR(transaction("RENAME l a"), "nil");
  CHECK_STR(transaction("EXPIRE a 100"), "nil");
  CHECK_STR(transaction("FLUSHALL"), "nil");
  CHECK_STR(transaction("FLUSHALL"), "[PONG]");
  CHECK_STR(transaction("ZADD a 1 a"), "nil");
  // UNWATCH, DISCARD and EXEC remove the watches
  run("WATCH a");
  other("DEL a");
  CHECK_STR(run("UNWATCH"), "OK");
  run("MULTI");
  CHECK_STR(run("EXEC"), "[]");
  // expiration
  run("SET a 1 PX 20");
  run("WATCH a");
  delay(30);
  run("MULTI");
  CHECK_STR(run("EXEC"), "nil");
}

TEST_CASE(publish_subscribe) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  TestSession sub(f.db);
  CHECK_STR(run("PUBLISH news 1"), "0");
  CHECK_STR(sub("SUBSCRIBE news other"), "[\"subscribe\" \"news\" 1] [\"subscribe\" \"other\" 2]");
  CHECK_STR(sub("PSUBSCRIBE n*"), "[\"psubscribe\" \"n*\" 3]");
  CHECK_STR(run("PUBLISH news hello"), "2");
  CHECK_STR(sub.receive(), "[\"message\" \"news\" \"hello\"] [\"pmessage\" \"n*\" \"news\" \"hello\"]");
  CHECK_STR(run("PUBSUB CHANNELS"), "[\"news\" \"other\"]");
  CHECK_STR(run("PUBSUB CHANNELS o*"), "[\"other\"]");
  CHECK_STR(run("PUBSUB NUMSUB news nix"), "[\"news\" 1 \"nix\" 0]");
  CHECK_STR(run("PUBSUB NUMPAT"), "1");
  CHECK(sub("GET a").find("(ERR Can't execute 'get'") == 0);
  CHECK_STR(sub("PING"), "[\"pong\" \"\"]");
  CHECK_STR(sub("PING a"), "[\"pong\" \"a\"]");
  CHECK_STR(sub("UNSUBSCRIBE news"), "[\"unsubscribe\" \"news\" 2]");
  CHECK_STR(sub("UNSUBSCRIBE"), "[\"unsubscribe\" \"other\" 1]");
  CHECK_STR(sub("PUNSUBSCRIBE"), "[\"punsubscribe\" \"n*\" 0]");
  CHECK_STR(sub("UNSUBSCRIBE"), "[\"unsubscribe\" nil 0]");
  CHECK_STR(sub("GET a"), "nil");
  // closed connections do not receive any messages
  sub("SUBSCRIBE news");
  sub.connection.stop();
  CHECK_STR(run("PUBLISH news 1"), "0");
}

TEST_CASE(authentication) {
  Fixture f;
  auto run = [&](const std::string& cmd) { return f.run(cmd); };
  CHECK(run("AUTH x").find("(ERR AUTH <password> called without any password") == 0);
  f.db.setPassword("secret");
  CHECK_STR(run("GET a"), "(NOAUTH Authentication required.)");
  CHECK_STR(run("PING"), "(NOAUTH Authentication required.)");
  CHECK(run("HELLO").find("(NOAUTH HELLO must be called") == 0);
  for (const char* cmd : {"AUTH wrong", "AUTH secre", "AUTH secretsecret", "AUTH ''",
                          "AUTH root secret", "HELLO 2 AUTH default x"}) {
    CHECK_STR(run(cmd), "(WRONGPASS invalid username-password pair or user is disabled.)");
    CHECK_STR(run("PING"), "(NOAUTH Authentication required.)");
  }
  CHECK_STR(run("AUTH secret"), "OK");
  CHECK_STR(run("PING"), "PONG");
  run("RESET");
  CHECK_STR(run("PING"), "(NOAUTH Authentication required.)");
  CHECK(run("HELLO 2 AUTH default secret").find("[\"server\"") == 0);
  CHECK_STR(run("PING"), "PONG");
  // defined by a client
  CHECK_STR(run("CONFIG SET requirepass ''"), "OK");
  TestSession other(f.db);
  CHECK_STR(other("PING"), "PONG");
  CHECK_STR(run("CONFIG SET requirepass new"), "OK");
  CHECK_STR(run("PING"), "PONG");
  CHECK_STR(other("PING"), "(NOAUTH Authentication required.)");
}

TEST_CASE(max_memory) {
  // values are removed from the RAM if there is a storage: see test_storage
  if (mode != Mode::Memory) return;
  size_t before = redisUsedMemory();
  {
    Fixture f;
    auto run = [&](const std::string& cmd) { return f.run(cmd); };
    size_t limit = f.db.usedMemory() + 20000;
    f.db.setMaxMemory(limit);
    std::string value(100, 'x');
    std::string result;
    int count = 0;
    for (; count < 1000; count++) {
      result = run("SET key" + std::to_string(count) + " " + value);
      if (result != "OK") break;
    }
    CHECK_STR(result, "(OOM command not allowed when used memory > 'maxmemory'.)");
    CHECK(count > 50 && count < 200);
    CHECK(f.db.usedMemory() < limit + 1000);
    // we can still read and delete
    CHECK_STR(run("STRLEN key1"), "100");
    CHECK_STR(run("DEL key1 key2"), "2");
    CHECK_STR(run("SET key1 a"), "OK");
    run("RPUSH l a b c");
    run("SADD s a b c");
    run("HSET h a b");
    run("ZADD z 1 a");
  }
  // everything has been released
  CHECK(redisUsedMemory() == before);
}

int main() {
  int result = 0;
  for (Mode m : {Mode::Memory, Mode::Cached, Mode::FilesOnly}) {
    mode = m;
    printf("--- %s\n", m == Mode::Memory   ? "memory"
                       : m == Mode::Cached ? "files with cache"
                                           : "files only");
    result |= runTests();
  }
  return result;
}
