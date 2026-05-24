#pragma once

#include <Poco/JSON/Object.h>
#include <string>

struct EventEnvelope {
    std::string eventId;
    std::string eventType;
    std::string occurredAt;
    int version = 1;

    Poco::JSON::Object::Ptr payload;
};