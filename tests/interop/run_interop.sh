#!/bin/bash
# Compares TinyREDIS with the official Redis server which runs in docker:
# - compare.py sends the same commands to both servers
# - the RedisClient accesses the official server
# - redis-cli and redis-benchmark access TinyREDIS
#
# usage: run_interop.sh <build/tests directory> [number of random commands]
BIN=${1:-build/tests}
COUNT=${2:-30000}
DIR=$(cd "$(dirname "$0")" && pwd)
IMAGE=${REDIS_IMAGE:-redis:8-alpine}
OFFICIAL=${OFFICIAL_PORT:-26379}
TINY=${TINY_PORT:-26380}
rc=0

ID=$(docker run -d --rm -p 127.0.0.1:$OFFICIAL:6379 "$IMAGE" redis-server --save "" --protected-mode no) || exit 1
REDIS_TEST_PORT=$TINY "$BIN/redis-interop-server" > /dev/null &
PID=$!
DATA=$(mktemp -d)
REDIS_TEST_PORT=$((TINY + 1)) REDIS_TEST_DIR=$DATA/files REDIS_TEST_CACHED=0 "$BIN/redis-interop-server" > /dev/null &
PID="$PID $!"
trap 'docker kill $ID > /dev/null; kill $PID; rm -r "$DATA"' EXIT
for _ in $(seq 50); do
  docker exec "$ID" redis-cli ping > /dev/null 2>&1 && break
  sleep 0.1
done
cli() { docker run --rm -i --network host "$IMAGE" "$@"; }

echo "--- same replies as the official server"
python3 "$DIR/compare.py" $OFFICIAL $TINY "$COUNT" || rc=1
echo "--- same replies with the data in files"
python3 "$DIR/compare.py" $OFFICIAL $((TINY + 1)) "$COUNT" || rc=1
echo "--- RedisClient with the official server"
REDIS_TEST_PORT=$OFFICIAL "$BIN/redis-interop-client" || rc=1
echo "--- collections with the official server"
REDIS_TEST_PORT=$OFFICIAL "$BIN/redis-interop-collections" || rc=1
echo "--- collections with TinyREDIS"
REDIS_TEST_PORT=$TINY "$BIN/redis-interop-collections" || rc=1
echo "--- redis-cli with TinyREDIS"
cli redis-cli -p $TINY flushall > /dev/null
[ "$(cli redis-cli -p $TINY set hello world)" = "OK" ] || { echo "FAIL set"; rc=1; }
[ "$(cli redis-cli -p $TINY get hello)" = "world" ] || { echo "FAIL get"; rc=1; }
[ "$(cli redis-cli -p $TINY --scan)" = "hello" ] || { echo "FAIL scan"; rc=1; }
echo "--- redis-benchmark with TinyREDIS"
cli redis-benchmark -p $TINY -q -n 10000 -c 10 -t ping,set,get,incr,lpush,rpop,sadd,hset,spop,zadd,zpopmin,lrange_100,mset | tr '\r' '\n' | grep "per second" || rc=1
[ $rc = 0 ] && echo "interop tests: ok" || echo "interop tests: FAILED"
exit $rc
