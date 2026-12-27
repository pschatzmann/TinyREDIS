#!/usr/bin/env python3
"""Sends the same commands to the official Redis server and to TinyREDIS and
compares the raw replies byte by byte.

usage: compare.py <port of official server> <port of TinyREDIS> [random commands]
The content of both databases is deleted!
"""
import random
import socket
import sys


class Connection:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=10)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.file = self.sock.makefile("rb")

    def send(self, args):
        data = b"*%d\r\n" % len(args)
        for arg in args:
            data += b"$%d\r\n%s\r\n" % (len(arg), arg)
        self.sock.sendall(data)

    def read(self):
        """Provides the reply as nested lists of raw data"""
        line = self.file.readline()
        if line[:1] == b"$" and line != b"$-1\r\n":
            return line + self.file.read(int(line[1:]) + 2)
        if line[:1] == b"*" and line != b"*-1\r\n":
            return [self.read() for _ in range(int(line[1:]))]
        return line

    def command(self, args):
        self.send(args)
        return self.read()


def split(line):
    """Splits by blanks: supports '' for empty strings and _ for blanks"""
    return [b"" if a == "''" else a.replace("_", " ").encode("latin1") for a in line.split()]


# replies where the order is not defined
UNSORTED = {b"keys", b"smembers", b"sinter", b"sunion", b"sdiff", b"hkeys", b"hvals", b"srandmember"}
UNSORTED_PAIRS = {b"hgetall"}
SCANS = {b"scan", b"sscan", b"hscan", b"zscan"}


def normalize(args, reply):
    cmd = args[0].lower()
    if isinstance(reply, list):
        if cmd in UNSORTED:
            return sorted(reply)
        if cmd in UNSORTED_PAIRS:
            return sorted(zip(reply[::2], reply[1::2]))
        if cmd in SCANS and len(reply) == 2:
            return [reply[0], sorted(reply[1])]
    if cmd in (b"incrbyfloat", b"hincrbyfloat") and reply[:1] == b"$":
        # the official server uses 80 bits: this shows different rounding errors
        return float("%.13g" % float(reply.split(b"\r\n")[1]))
    if cmd in (b"pttl", b"pexpiretime") and reply[1:2] != b"-":
        return b"%d" % round(int(reply[1:]) / 1000)
    return reply


SCRIPT = """
ping; ping a; ping a b; echo a; echo; nix; Nix a b c; get; get a b; select 0; select x; select -1
client getname; client setname x; client getname; client setname a_b; config get maxmemory
config get maxmemory-policy; config set nix 1; auth x; auth default x; auth a b; auth a b c
hello 4; hello x; hello 2 xx; flushall xx; flushdb async; dbsize
set a 1; get a; set a 2 nx; set b 2 xx; set a 3 xx get; set a 4 nx get; set new 1 nx get; set a 4 nx xx
set a 4 ex; set a 4 ex 1 px 1; set a 4 ex 1 keepttl; set a 4 ex 0; set a 4 ex -1; set a 4 ex x; set a 1 foo
set a 4 ex 9223372036854775807; set a 4 px 9223372036854775807; set a 1 ex 100; ttl a; set a 1 keepttl; ttl a
set a 1 px 100000; ttl a; set a 1 exat 9999999999; expiretime a; pexpiretime a; set a 1 exat 1; exists a
set a 1 pxat 9999999999999; expiretime a; ttl nix; expiretime nix; setnx a 1; setnx a2 1; getset a 5; ttl a; getdel a; getdel a
setex a 100 1; ttl a; setex a 0 1; setex a x 1; psetex a 100000 1; ttl a; psetex a -1 1; getex a persist; ttl a
getex a ex 10; ttl a; getex a; ttl a; getex a foo; getex a ex 0; getex a ex; getex a persist ex 1; getex nix ex 0; getex a exat 1; exists a
mset a 1 b 2; mset a 1 b; mget a b nix; msetnx b 3 z 3; msetnx y 3 z 4; msetnx a; mset a
append s Hello; append s _World; get s; strlen s; strlen nix
getrange s 0 4; getrange s -5 -1; getrange s 5 2; getrange s 0 100; getrange s -100 -100; getrange s -100 2; getrange s -1 -5; getrange s 3 -100; getrange s 100 200; getrange nix 0 1; getrange s a 1; substr s 0 1
setrange s 6 Redis; get s; setrange nix 5 ''; exists nix; setrange s -1 a; setrange s 999999999 a; setrange pad 5 a; get pad; setrange s x a
incr i; incrby i 10; decr i; decrby i 20; incrby i x; incrby i 1.5; decrby i -9223372036854775808; set i 9223372036854775807; incr i; set i -9223372036854775808; decr i; set i abc; incr i; set i _1; incr i; set i 01; incr i
incrbyfloat i a; incrbyfloat f 10.5; incrbyfloat f 0.1; incrbyfloat f -5; incrbyfloat f 5e3; incrbyfloat f inf; incrbyfloat f nan; incrbyfloat f 0.2; incrbyfloat f _1; incrbyfloat g 0.1; incrbyfloat g 0.2; incrbyfloat g 1e20; incrbyfloat n 0.0001; incrbyfloat n -0.0001; incrbyfloat n ''
setbit bi 7 1; setbit bi 7 1; get bi; getbit bi 7; getbit bi 6; getbit bi 700; setbit bi 7 0; setbit bi -1 0; setbit bi 9999999999999 1; setbit bi 0 2; setbit bi 100 1; strlen bi; getbit bi x
set bc foobar; bitcount bc; bitcount bc 1 1; bitcount bc 5 30 bit; bitcount bc 1; bitcount bc 0 -1 byte; bitcount bc 0 -1 xx; bitcount bc -100 -100; bitcount nix; bitcount bc 3 2; bitcount bc 1 1 bit 1; bitcount bc a b
keys *; keys a*; keys [a-c]; keys ?; keys nix*; keys [^a]; exists a a b nix; touch a nix; type a; type nix; del a a nix; unlink b; dbsize
rename nix x; set k1 x; set k2 y; rename k1 k3; get k3; exists k1; rename k3 k3; renamenx k3 k2; renamenx k3 k3; renamenx k3 k4; rename k4 k2; get k2; renamenx nix a
copy k2 k5; copy k2 k5; copy k2 k5 replace; copy k5 k5; copy nix k5; copy k2 k5 foo; copy k2 k6 db 0; copy k2 k6 db x
expire nix 100; expire k2 100; ttl k2; expire k2 200 nx; expire k2 50 gt; expire k2 200 gt; expire k2 300 lt; expire k2 100 lt; expire k2 100 gt lt; expire k2 100 nx xx; expire k2 100 xx gt; expire k2 1 aa; expire k2 9223372036854775807; expire k2 x; persist k2; persist k2; persist nix; expire k2 100 xx; expire k2 100 gt; expire k2 100 lt; pexpire k2 200000; ttl k2; pttl k2; expireat k2 9999999999; expiretime k2; pexpireat k2 9999999999000; expireat k2 1; exists k2; set k2 1; expire k2 -1; exists k2; pexpireat nix -9223372036854775808; set k2 1; pexpire k2 -9223372036854775808
flushall; hset h a 1 b 2; hset h a 3 c 4; hset h a; hset h a 1 b; hmset h d 5; hmset h d; hget h a; hget h x; hget nix x; hmget h a x b; hmget nix a; hmget h; hgetall h; hgetall nix; hkeys h; hvals h; hlen h; hlen nix; hstrlen h a; hstrlen h x; hexists h a; hexists h x; hsetnx h a 9; hsetnx h e 9; hdel h a b x; hdel nix a
hincrby h e 1; hincrby h n -5; hincrby h n x; hincrbyfloat h e 0.5; hincrby h e 1; hset h t text; hincrbyfloat h t 1; hincrbyfloat h t x; hincrbyfloat h q inf; hincrby h t 1; hset h big 9223372036854775807; hincrby h big 1; hincrbyfloat h new 1.10
hscan h 0; hscan h 0 match [ct]; hscan h 0 match c novalues; hscan nix 0; hscan h x; hscan h 0 count 0; hscan h 0 count x; hscan h 0 foo; sscan h 0; hdel h c d e n t big new; exists h
scan 0; scan 0 match nix; scan x; scan -1; scan 0 count 0; scan 0 count; scan 0 type hash; scan 0 xx 1
rpush l b c; lpush l a z; lpush l; lrange l 0 -1; lrange l -2 100; lrange l 1 2; lrange l 3 1; lrange l -100 1; lrange l 100 200; lrange nix 0 -1; lrange l a b; lpushx nix a; rpushx l d; llen l; llen nix; lindex l 0; lindex l -1; lindex l 3; lindex l 5; lindex l -6; lindex l x; lindex nix x; lset l 1 A; lset l 9 A; lset l x A; lset nix 0 A; lset nix x A
lpop l; rpop l 2; lpop l 0; lpop l -1; lpop l x; lpop l 1 2; lpop nix; lpop nix 1; lpop nix 0; linsert l before b x; linsert l after b y; linsert l after nix y; linsert nix after b y; linsert l xx b y; lrange l 0 -1; ltrim l 1 -2; lrange l 0 -1; ltrim l a b; ltrim nix 0 1; ltrim l 5 6; exists l
rpush l a b a c a; lrem l -2 a; lrange l 0 -1; rpush l a; lrem l 1 a; lrange l 0 -1; lrem l 0 nix; lrem l x a; lrem nix 0 a; rpoplpush l m; rpoplpush nix m; lmove l l left right; lrange l 0 -1; lmove l m left left; lmove l m up left; lmove l m left up; lrange m 0 -1; lrem l 0 b; exists l; lpop m 10; exists m
rpush one a; rpoplpush one one; lrange one 0 -1; lmove one one left left; lrange one 0 -1
sadd s a b b c; sadd s a; sadd s; smembers s; smembers nix; scard s; scard nix; sismember s a; sismember nix a; smismember s a x; smismember nix a; srem s a x; srem nix a; sadd t b x y; sinter s t; sunion s t nix; sdiff t s; sdiff nix t; sinter s nix; sinter nix; sunionstore u s t; sinterstore u s u; smembers u; sdiffstore u s s; exists u; sunionstore u nix; sunionstore u
smove s t c; smove s t c; smove s s b; smove nix t b; smembers t; smove s n b; exists s; sscan t 0 match [xy]; sscan nix 0; srandmember t 10; srandmember nix; srandmember nix 1; srandmember t 0; srandmember t x; srandmember t 1 1; spop nix; spop nix 1; spop t -1; spop t x; spop t 0; spop t 1 1; spop n; exists n
zadd z 1 a 2 b 3 c; zadd z 1.5 a; zadd z ch 1 a 4 d; zadd z nx 9 a; zadd z xx 9 x; zadd z gt ch 0 a; zadd z lt ch 0 a; zadd z incr 1 a; zadd z nx incr 1 a; zadd z xx incr 1 nix; zadd nix xx incr 1 a; zadd nix xx 1 a; exists nix; zadd z gt incr -1 a; zadd z nx xx 1 a; zadd z nx gt 1 a; zadd z gt lt 1 a; zadd z incr 1 a 2 b; zadd z 1 n x m; zadd z 1 a 2; zadd z nan a; zadd z 1; zadd z nx ch
zcard z; zcard nix; zscore z a; zscore z x; zscore nix a; zmscore z a x; zmscore nix a; zincrby z 0.5 b; zincrby z x b; zincrby newz 2 m; zrank z c; zrevrank z c; zrank z x; zrank nix a
zrange z 0 -1; zrange z 0 1 withscores; zrange z 0 1 rev; zrevrange z 0 1; zrevrange z 0 1 withscores; zrange z 5 6; zrange z 0 1 limit 0 1; zrange z a b; zrange nix 0 -1; zrange z 0 1 foo; zrange z -2 -1; zrevrange z 0 1 rev; zrange z 0
zrangebyscore z 1 3; zrangebyscore z (1 (3; zrangebyscore z -inf +inf limit 1 2; zrangebyscore z -inf +inf limit 9 2; zrangebyscore z -inf +inf limit -1 2; zrangebyscore z -inf +inf limit 1 -1; zrangebyscore z -inf +inf limit x 2; zrangebyscore z a b; zrangebyscore z nan 1; zrangebyscore z ( 1; zrangebyscore z 1 2 limit 1; zrevrangebyscore z 3 1 limit 0 2; zrevrangebyscore z 3 1 withscores; zrevrangebyscore z 1 3; zrange z 3 (1 byscore rev withscores; zrange z 3 1 byscore; zrange z 1 3 byscore limit 1 1
zcount z 1 (4; zcount nix 1 4; zcount z a 4; zrem z a x; zrem nix a; zpopmin z; zpopmax z 1; zpopmax z 0; zpopmax z -1; zpopmax z x; zpopmax z 1 2; zpopmax z 9; exists z; zpopmin z; zpopmin z 1
zadd z 1 c 1 a 1 b 2 d 3 e; zrange z 0 -1; zscan z 0 match [de]; zscan nix 0; zremrangebyrank z 0 1; zremrangebyrank z a 1; zremrangebyrank nix 0 1; zremrangebyscore z (1 2; zremrangebyscore z a 2; zrange z 0 -1; zadd z inf i -inf j; zscore z i; zscore z j; zincrby z -inf i; zremrangebyscore z -inf inf; exists z
zadd d 1e20 a 1e21 b 1.5e-7 c 0.00001 d 123456789.125 e 1e300 f 3.0 g 1e-10 h 0.1 i -0.5 j 1234567890123456789 k 0.30000000000000004 l 1.7976931348623157e308 m 5e-324 n -0 o 12345678901234567 q; zrange d 0 -1 withscores
flushall; set str 1; rpush list a; sadd set a; hset hash a 1; zadd zset 1 a
"""

TRANSACTIONS = """
exec; discard; multi; multi; set a 1; exec; multi; set a 1; incr a; lpush a 1; get a; exec; get a
multi; set a 5; discard; get a; multi; set a 5; nix; exec; get a; multi; get; exec; multi; exec; multi; watch a; exec
watch a; set a 1; multi; ping; exec; watch a; unwatch; multi; ping; exec; watch nix; multi; get nix; exec; unwatch
multi; reset; exec; multi; ping; quit
"""

SUBSCRIBE = """
unsubscribe; punsubscribe; subscribe a; psubscribe b*; get a; ping; ping x; subscribe; subscribe a; unsubscribe a; unsubscribe nix; punsubscribe b*; ping; get nix
"""

TYPES = """
get append:x incr incrby:1 incrbyfloat:1 strlen getrange:0:1 setrange:0:a setbit:1:1 getbit:1 bitcount getset:1 getdel getex set:1:get mget
llen lpush:a rpop lrange:0:1 lindex:0 lset:0:a lrem:0:a ltrim:0:1 linsert:before:a:b rpoplpush:list lmove:list:left:left lpushx:a
scard sadd:x srem:x sismember:x smembers spop srandmember smismember:a sinter sunionstore:x smove:x:y sscan:0
hlen hset:a:b hget:a hgetall hdel:x hincrby:a:1 hmget:a hexists:a hscan:0 hsetnx:q:1 hincrbyfloat:a:1
zcard zadd:1:b zscore:a zrange:0:1 zrem:x zpopmin zcount:0:1 zrank:a zincrby:1:a zremrangebyrank:5:6 zscan:0 zmscore:a type copy:copied:replace
"""

failures = 0
count = 0


def check(reference, tested, args):
    global failures, count
    count += 1
    raw = reference.command(args), tested.command(args)
    expected, actual = (normalize(args, r) for r in raw)
    if expected != actual:
        failures += 1
        if failures <= 40:
            print("DIFF", b" ".join(args).decode("latin1"), "\n   redis:", expected, "\n   tiny :", actual)


def run_script(ports, script):
    connections = [Connection(p) for p in ports]
    for line in script.strip().splitlines():
        for cmd in line.split(";"):
            check(*connections, split(cmd))
    return connections


def run_random(ports, number):
    """Random commands with deterministic replies on a few keys of all types"""
    connections = [Connection(p) for p in ports]
    rnd = random.Random(4711)
    keys = ["k%d" % j for j in range(8)]
    val = ["a", "b", "c", "d", "e", "1", "2", "10", "-3", "1.5", "''"]
    num = ["0", "1", "2", "3", "-1", "-2", "-3", "5", "100", "-100", "x"]
    score = ["1", "2", "2.5", "-1", "(1", "(2", "-inf", "+inf", "0.1", "1e3"]
    K, V, N, S = keys, val, num, score
    templates = [
        ("get", K), ("set", K, V), ("setnx", K, V), ("append", K, V), ("incrby", K, N), ("incrbyfloat", K, S),
        ("getrange", K, N, N), ("setrange", K, N, V), ("setbit", K, N, ["0", "1"]), ("bitcount", K, N, N), ("bitcount", K, N, N, ["bit"]),
        ("strlen", K), ("del", K), ("exists", K, K), ("type", K), ("rename", K, K), ("copy", K, K, ["replace"]), ("keys", ["k[0-3]", "*", "k?"]),
        ("ttl", K), ("expire", K, ["100", "200", "-1"], ["nx", "xx", "gt", "lt"]), ("persist", K),
        ("lpush", K, V, V), ("rpush", K, V), ("lpop", K), ("rpop", K, N), ("lrange", K, N, N), ("ltrim", K, N, N), ("lindex", K, N),
        ("lset", K, N, V), ("lrem", K, N, V), ("linsert", K, ["before", "after"], V, V), ("lmove", K, K, ["left", "right"], ["left", "right"]),
        ("sadd", K, V, V), ("srem", K, V), ("smembers", K), ("sinter", K, K), ("sunion", K, K), ("sdiff", K, K),
        ("sinterstore", K, K, K), ("sunionstore", K, K, K), ("sdiffstore", K, K, K), ("smove", K, K, V), ("sismember", K, V),
        ("hset", K, V, V), ("hget", K, V), ("hdel", K, V), ("hgetall", K), ("hincrby", K, V, N), ("hincrbyfloat", K, V, S), ("hmget", K, V, V),
        ("zadd", K, S, V, S, V), ("zadd", K, ["gt", "lt", "nx", "xx", "ch"], S, V), ("zadd", K, ["incr"], S, V), ("zincrby", K, S, V), ("zrem", K, V),
        ("zrange", K, N, N, ["withscores"]), ("zrevrange", K, N, N), ("zrangebyscore", K, S, S), ("zrevrangebyscore", K, S, S, ["limit"], N, N),
        ("zrange", K, S, S, ["byscore"], ["rev"]), ("zcount", K, S, S), ("zrank", K, V), ("zrevrank", K, V), ("zpopmin", K), ("zpopmax", K, N),
        ("zremrangebyrank", K, N, N), ("zremrangebyscore", K, S, S), ("zscore", K, V), ("dbsize",),
    ]
    for _ in range(number):
        t = rnd.choice(templates)
        cmd = " ".join([t[0]] + [rnd.choice(options) for options in t[1:]])
        check(*connections, split(cmd))


def main():
    ports = [int(p) for p in sys.argv[1:3]]
    number = int(sys.argv[3]) if len(sys.argv) > 3 else 100000
    connections = run_script(ports, SCRIPT)
    # all commands with all types
    for key in ("str", "list", "set", "hash", "zset"):
        for item in TYPES.split():
            name, *args = item.split(":")
            for c in connections:
                c.command([b"flushall"])
                for setup in ("set str 1", "rpush list a", "sadd set a", "hset hash a 1", "zadd zset 1 a"):
                    c.command(split(setup))
            check(*connections, split(" ".join([name, key] + args)))
            for state in ("dbsize", "get str", "lrange list 0 -1", "smembers set", "hgetall hash", "zrange zset 0 -1"):
                check(*connections, split(state))
    for c in connections:
        c.command([b"flushall"])
    run_script(ports, TRANSACTIONS)
    run_script(ports, SUBSCRIBE)
    run_random(ports, number)
    print("%d commands compared, %d differences" % (count, failures))
    sys.exit(1 if failures else 0)


main()
