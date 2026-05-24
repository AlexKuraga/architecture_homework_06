#include "RedisCache.h"

RedisCache::RedisCache()
    : redis_("tcp://redis:6379")
{
}

std::optional<std::string> RedisCache::get(const std::string& key) {
    return redis_.get(key);
}

void RedisCache::set(
    const std::string& key,
    const std::string& value,
    long long ttlSeconds
) {
    redis_.setex(key, ttlSeconds, value);
}

void RedisCache::del(const std::string& key) {
    redis_.del(key);
}

long long RedisCache::increment(
    const std::string& key
) {
    return redis_.incr(key);
}

void RedisCache::expire(
    const std::string& key,
    long long seconds
) {
    redis_.expire(key, seconds);
}

long long RedisCache::ttl(
    const std::string& key
) {
    return redis_.ttl(key);
}