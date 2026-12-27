// Tests for the storage of the data in files
#include <SD.h>

#include <memory>

#include "MemoryFileSystem.h"
#include "TestHarness.h"

using Storage = RedisFileStorage<MemoryFileSystem>;

struct Fixture {
  MemoryFileSystem fs;
  Storage storage{fs};
  std::unique_ptr<RedisDatabase> db;
  std::unique_ptr<TestSession> session;

  Fixture() { restart(); }

  bool restart() {
    session.reset();
    db.reset(new RedisDatabase(storage));
    bool result = db->begin();
    session.reset(new TestSession(*db));
    return result;
  }
  std::string run(const std::string& cmd) { return (*session)(cmd); }
};

TEST_CASE(restart) {
  Fixture f;
  f.run("SET s 'a b'");
  f.run("SET empty ''");
  f.run("SET '' nokey");
  f.run("SET 'a/b:?*' x");
  f.run("RPUSH l c a b a");
  f.run("HSET h f1 1 f2 2");
  f.run("SADD set x y z");
  f.run("ZADD z 1.5 b -1 a inf c");
  f.run("SET deleted 1");
  f.run("DEL deleted");
  std::string expected = dump(*f.db);
  for (int j = 0; j < 3; j++) {
    CHECK(f.restart());
    CHECK_STR(dump(*f.db), expected);
  }
  CHECK(f.fs.files.size() == 8);
  CHECK_STR(f.run("LRANGE l 0 -1"), "[\"c\" \"a\" \"b\" \"a\"]");
  CHECK_STR(f.run("ZRANGE z 0 -1 WITHSCORES"),
            "[\"a\" \"-1\" \"b\" \"1.5\" \"c\" \"inf\"]");
  f.run("FLUSHALL");
  CHECK(f.fs.files.empty());
  f.restart();
  CHECK_STR(f.run("DBSIZE"), "0");
}

TEST_CASE(expiration_after_restart) {
  Fixture f;
  f.run("SET a 1 EX 100");
  f.run("SET b 1");
  f.run("EXPIRE b 200");
  f.run("SET c 1 EX 100");
  f.run("PERSIST c");
  f.run("SET d 1 PX 20");
  delay(30);
  f.restart();
  int a = atoi(f.run("TTL a").c_str()), b = atoi(f.run("TTL b").c_str());
  CHECK(a >= 99 && a <= 100);
  CHECK(b >= 199 && b <= 200);
  CHECK_STR(f.run("TTL c"), "-1");
  CHECK_STR(f.run("GET d"), "nil");
  // expired files are deleted
  uint32_t start = millis();
  while (f.fs.files.size() > 3 && millis() - start < 2000) f.db->doLoop();
  CHECK(f.fs.files.size() == 3);
}

TEST_CASE(cache_reads) {
  Fixture f;
  f.run("SET a 1");
  f.restart();
  // keys are available without reading any file
  f.fs.opened = 0;
  for (const char* cmd : {"EXISTS a", "TYPE a", "TTL a", "KEYS *", "SCAN 0", "DBSIZE", "PERSIST a"}) f.run(cmd);
  CHECK(f.fs.opened == 0);
  CHECK_STR(f.run("GET a"), "\"1\"");
  CHECK(f.fs.opened == 1);
  for (int j = 0; j < 10; j++) f.run("GET a");
  CHECK(f.fs.opened == 1);
  // without cache
  f.db->setCached(false);
  f.run("GET a");
  f.fs.opened = 0;
  for (int j = 0; j < 10; j++) CHECK_STR(f.run("GET a"), "\"1\"");
  CHECK(f.fs.opened == 10);
  CHECK_STR(f.run("SET a 2"), "OK");
  CHECK_STR(f.run("SET a 3 GET"), "\"2\"");
  CHECK_STR(f.run("GET a"), "\"3\"");
}

TEST_CASE(cache_is_limited) {
  Fixture f;
  size_t limit = f.db->usedMemory() + 60000;
  f.db->setMaxMemory(limit);
  std::string value(1000, 'x');
  // 200 kB of data
  for (int j = 0; j < 200; j++) {
    CHECK_STR(f.run("SET key" + std::to_string(j) + " " + value + std::to_string(j)), "OK");
    CHECK_STR(f.run("STRLEN key0"), "1001");  // is always in use
    CHECK(f.db->usedMemory() <= limit);
  }
  f.fs.opened = 0;
  f.run("GET key0");
  CHECK(f.fs.opened == 0);
  for (int j = 0; j < 200; j++) {
    CHECK(f.run("GET key" + std::to_string(j)) == "\"" + value + std::to_string(j) + "\"");
    CHECK(f.db->usedMemory() <= limit);
  }
  CHECK(f.fs.opened > 100);
  // the keys do not fit into the RAM
  std::string result;
  int count = 0;
  for (; count < 5000 && (result.empty() || result == "OK"); count++) {
    result = f.run("SET new" + std::to_string(count) + " 1");
  }
  CHECK_STR(result, "(OOM command not allowed when used memory > 'maxmemory'.)");
  CHECK(f.run("GET key7") == "\"" + value + "7\"");
}

TEST_CASE(write_delay) {
  Fixture f;
  f.db->setWriteDelay(50);
  f.fs.written = 0;
  for (int j = 0; j < 100; j++) f.run("INCR a");
  f.run("SET b 1");
  f.run("DEL b");
  CHECK(f.fs.written == 0);
  CHECK(f.run("INFO persistence").find("rdb_changes_since_last_save:2") != std::string::npos);
  uint32_t start = millis();
  while (f.fs.written == 0 && millis() - start < 2000) f.db->doLoop();
  CHECK(millis() - start >= 40);
  CHECK(f.fs.written == 1);
  CHECK(f.fs.files.size() == 1);
  // delete and create again before it is saved
  f.run("DEL a");
  f.run("RPUSH a 1");
  CHECK_STR(f.run("SAVE"), "OK");
  CHECK(f.fs.files.size() == 1);
  f.run("DEL a");
  f.run("SET a 5");
  f.run("FLUSHALL");
  f.run("SET c 1");
  CHECK(f.db->save());
  CHECK(f.fs.files.size() == 1);
  f.restart();
  CHECK_STR(f.run("KEYS *"), "[\"c\"]");
  RedisDatabase memory;
  CHECK_STR(TestSession(memory)("SAVE"), "(ERR There is no storage)");
}

TEST_CASE(write_errors) {
  Fixture f;
  f.run("SET a 1");
  f.fs.failWrites = true;
  const char* error = "(MISCONF The changes could not be written to the storage)";
  CHECK_STR(f.run("SET a 2"), error);
  CHECK_STR(f.run("SET b 2"), error);
  CHECK_STR(f.run("SAVE"), error);
  CHECK_STR(f.run("PING"), "PONG");
  CHECK_STR(f.run("EXISTS a"), "1");
  // the prior value is still available
  RedisDatabase copy(f.storage);
  CHECK(copy.begin());
  CHECK_STR(dump(copy), "a=string <1>\n");
  // it is working again
  f.fs.failWrites = false;
  delay(1010);
  CHECK_STR(f.run("SET c 3"), "OK");
  f.restart();
  CHECK_STR(dump(*f.db), "a=string <2>\nc=string <3>\n");
  // no space left
  f.fs.spaceLimit = 60;
  CHECK_STR(f.run("SET a " + std::string(1000, 'x')), error);
  f.restart();
  CHECK_STR(dump(*f.db), "a=string <2>\nc=string <3>\n");
  f.fs.spaceLimit = -1;
  // transactions
  f.run("MULTI");
  f.run("SET a 4");
  f.fs.failWrites = true;
  CHECK_STR(f.run("EXEC"), error);
}

TEST_CASE(no_file_system) {
  MemoryFileSystem fs;
  Storage storage(fs);
  RedisDatabase db(storage);
  TestSession run(db);
  CHECK(run("SET a 1").find("(MISCONF The storage is not available") == 0);
  CHECK(run("GET a").find("(MISCONF The storage is not available") == 0);
  CHECK_STR(run("PING"), "PONG");
  fs.failWrites = true;
  CHECK(!db.begin());
  fs.failWrites = false;
  CHECK(db.begin());
  CHECK_STR(run("SET a 1"), "OK");
}

TEST_CASE(read_errors) {
  Fixture f;
  f.run("RPUSH l 1 2 3");
  f.run("SET s 1");
  f.restart();
  f.fs.failReads = true;
  const char* error = "(ERR The value could not be read from the storage)";
  CHECK_STR(f.run("LRANGE l 0 -1"), error);
  // must not replace the existing list
  CHECK_STR(f.run("RPUSH l 4"), error);
  CHECK_STR(f.run("INCR s"), error);
  f.fs.failReads = false;
  CHECK_STR(f.run("RPUSH l 4"), "4");
  CHECK_STR(f.run("INCR s"), "2");
}

TEST_CASE(damaged_files) {
  Fixture f;
  f.run("SET a hello");
  std::string path = f.fs.files.begin()->first;
  std::string original = *f.fs.files.begin()->second;
  // change each byte
  for (size_t j = 0; j < original.size(); j++) {
    std::string data = original;
    data[j] ^= 0x10;
    *f.fs.files[path] = data;
    CHECK(f.restart());
    bool inValue = j >= original.size() - 5;
    CHECK_STR(f.run("GET a"), inValue ? "(ERR The value could not be read from the storage)" : "nil");
    CHECK(f.storage.invalidFiles() == (inValue ? 0 : 1));
  }
  // damaged values can be replaced
  f.run("SET a new");
  f.restart();
  CHECK_STR(f.run("GET a"), "\"new\"");
  // incomplete files
  for (size_t len = 0; len < original.size(); len++) {
    f.fs.files.clear();
    f.fs.files[path] = std::make_shared<std::string>(original.substr(0, len));
    f.restart();
    CHECK_STR(f.run("DBSIZE"), "0");
    CHECK_STR(f.run("SET a x"), "OK");
    f.restart();
    CHECK_STR(f.run("GET a"), "\"x\"");
  }
  // other files are ignored
  f.fs.files["/redis/readme.txt"] = std::make_shared<std::string>("abc");
  f.fs.files["/redis/12345678.TXT"] = std::make_shared<std::string>("abc");
  f.restart();
  CHECK_STR(f.run("KEYS *"), "[\"a\"]");
}

TEST_CASE(hash_collisions) {
  // both names have the same FNV-1a hash
  CHECK(StoredKey::hashOf("costarring") == StoredKey::hashOf("liquid"));
  Fixture f;
  f.run("SET costarring 1");
  f.run("SET liquid 2");
  for (int j = 0; j < 3; j++) {
    f.run("INCR costarring");
    f.run("INCR liquid");
    f.restart();
  }
  CHECK_STR(f.run("MGET costarring liquid"), "[\"4\" \"5\"]");
  f.run("DEL costarring");
  f.restart();
  CHECK_STR(dump(*f.db), "liquid=string <5>\n");
}

/// The power fails at each possible point: all confirmed commands must be
/// available afterwards and the active command must be executed or not
TEST_CASE(power_failure) {
  const char* commands[] = {
      "SET a 1", "SET a 2", "RPUSH l 1 2 3", "LPOP l", "DEL a", "SET a 3",
      "HSET h f 1", "HSET h f 2 g 3", "INCR a", "RPUSH l 4", "DEL l", "SET costarring 1",
      "SET liquid 2", "SET costarring 3", "DEL liquid", "SADD a2 x", "EXPIRE h 100", "SPOP a2"};
  const int count = sizeof(commands) / sizeof(commands[0]);
  std::vector<std::string> expected = {""};
  RedisDatabase reference;
  TestSession runReference(reference);
  for (const char* cmd : commands) {
    runReference(cmd);
    expected.push_back(dump(reference));
  }
  int tested = 0;
  for (long limit = 0;; limit++, tested++) {
    Fixture f;
    f.fs.changes = 0;
    f.fs.powerLimit = limit;
    int active = 0;
    while (active < count) {
      f.run(commands[active]);
      if (f.fs.hasPowerFailed()) break;
      active++;
    }
    if (active == count) break;
    f.fs.powerLimit = -1;
    f.restart();
    std::string actual = dump(*f.db);
    if (actual != expected[active] && actual != expected[active + 1]) {
      CHECK_STR(actual, expected[active]);
      printf("    limit %ld: %s\n", limit, commands[active]);
    }
    // and we can continue
    for (int j = active + 1; j < count; j++) f.run(commands[j]);
    std::string last = dump(*f.db);
    f.restart();
    CHECK_STR(dump(*f.db), last);
  }
  printf("     %d power failures simulated\n", tested);
  CHECK(tested > 2 * count);
}

/// Removes the test directory: it contains no files any more
static bool removeDirectory(const char* dir) {
#if REDIS_DESKTOP
  return std::filesystem::remove(dir);
#else
  return SD.rmdir(dir);
#endif
}

/// Real files with the SD API: on a microcontroller SD.begin() must have been
/// called before
TEST_CASE(sd_library) {
  const char* dir = "/redis-unit-test";
#if REDIS_DESKTOP
  dir = "redis-test-data";
  std::filesystem::remove_all(dir);
#endif
  if (SD.exists(dir)) {
    CHECK(!"the test directory exists already");
    return;
  }
  std::string expected;
  {
    RedisFileStorage<SDClass> storage(SD, dir);
    RedisDatabase db(storage);
    CHECK(db.begin());
    TestSession run(db);
    run("SET a 1");
    run("SET a 2");
    run("HSET h x 1 y 2");
    CHECK_STR(run("RPUSH l " + std::string(bigSize(20000), 'x') + " b"), "2");
    run("SET d 1");
    run("DEL d");
    expected = dump(db);
  }
  {
    RedisFileStorage<SDClass> storage(SD, dir);
    RedisDatabase db(storage);
    db.setCached(false);
    CHECK(db.begin());
    CHECK(db.size() == 3);
    CHECK_STR(dump(db), expected);
    CHECK(storage.invalidFiles() == 0);
    TestSession run(db);
    run("FLUSHALL");
  }
  // this fails if there are any files left
  CHECK(removeDirectory(dir));
  CHECK(!SD.exists(dir));
}

int main() { return runTests(); }
