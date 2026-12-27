# Supported Commands

The replies and error messages are the same as the ones of the official server, which is checked by the
[automatic tests](desktop.md).

| Group | Commands |
|---|---|
| Connection | AUTH, CLIENT (GETNAME, ID, INFO, LIST, SETNAME), ECHO, HELLO, PING, QUIT, RESET, SELECT 0 |
| Server | COMMAND, CONFIG (GET, RESETSTAT, SET maxmemory, SET requirepass), DBSIZE, FLUSHALL, FLUSHDB, INFO, SAVE, TIME |
| Keys | COPY, DEL, EXISTS, EXPIRE, EXPIREAT, EXPIRETIME, KEYS, PERSIST, PEXPIRE, PEXPIREAT, PEXPIRETIME, PTTL, RANDOMKEY, RENAME, RENAMENX, SCAN, TOUCH, TTL, TYPE, UNLINK |
| Strings | APPEND, BITCOUNT, DECR, DECRBY, GET, GETBIT, GETDEL, GETEX, GETRANGE, GETSET, INCR, INCRBY, INCRBYFLOAT, MGET, MSET, MSETNX, PSETEX, SET, SETBIT, SETEX, SETNX, SETRANGE, STRLEN, SUBSTR |
| Hashes | HDEL, HEXISTS, HGET, HGETALL, HINCRBY, HINCRBYFLOAT, HKEYS, HLEN, HMGET, HMSET, HSCAN, HSET, HSETNX, HSTRLEN, HVALS |
| Lists | LINDEX, LINSERT, LLEN, LMOVE, LPOP, LPUSH, LPUSHX, LRANGE, LREM, LSET, LTRIM, RPOP, RPOPLPUSH, RPUSH, RPUSHX |
| Sets | SADD, SCARD, SDIFF, SDIFFSTORE, SINTER, SINTERSTORE, SISMEMBER, SMEMBERS, SMISMEMBER, SMOVE, SPOP, SRANDMEMBER, SREM, SSCAN, SUNION, SUNIONSTORE |
| Sorted Sets | ZADD, ZCARD, ZCOUNT, ZINCRBY, ZMSCORE, ZPOPMAX, ZPOPMIN, ZRANGE, ZRANGEBYSCORE, ZRANK, ZREM, ZREMRANGEBYRANK, ZREMRANGEBYSCORE, ZREVRANGE, ZREVRANGEBYSCORE, ZREVRANK, ZSCAN, ZSCORE |
| Publish / Subscribe | PSUBSCRIBE, PUBLISH, PUBSUB, PUNSUBSCRIBE, SUBSCRIBE, UNSUBSCRIBE |
| Transactions | DISCARD, EXEC, MULTI, UNWATCH, WATCH |

Not supported:

- The RESP3 protocol: some client libraries need to be configured to use RESP2 (e.g. `protocol=2`)
- Blocking commands (BLPOP...), streams, scripts, replication, clusters and multiple databases
- ZRANGE with BYLEX

Differences:

- INCRBYFLOAT and HINCRBYFLOAT provide a precision of 15 digits
- SAVE writes the open changes to the [storage](storage.md): without a storage you get an error
- The size of keys, values and commands is limited: see [Configuration](configuration.md)
- HSCAN, SSCAN and ZSCAN provide all entries at once, like the official server for small collections.
