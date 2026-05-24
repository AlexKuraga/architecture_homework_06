#pragma once

#include <sw/redis++/redis++.h>
#include <optional>
#include <string>

class RedisCache {
public:
    RedisCache();

    std::optional<std::string> get(const std::string& key);

    void set(
        const std::string& key,
        const std::string& value,
        long long ttlSeconds
    );

    void del(const std::string& key);

    long long increment(const std::string& key);

    void expire(
        const std::string& key,
        long long seconds
    );

    long long ttl(const std::string& key);

private:
    sw::redis::Redis redis_;
};