#pragma once

#include "EventEnvelope.h"

#include <Poco/UUIDGenerator.h>
#include <Poco/DateTimeFormatter.h>
#include <Poco/Timestamp.h>

class EventFactory {
public:

    static std::string generateId() {
        return Poco::UUIDGenerator::defaultGenerator()
            .createRandom()
            .toString();
    }

    static std::string nowUtc() {
        return Poco::DateTimeFormatter::format(
            Poco::Timestamp(),
            "%Y-%m-%dT%H:%M:%SZ"
        );
    }

    static EventEnvelope create(
        const std::string& type,
        Poco::JSON::Object::Ptr payload
    ) {
        EventEnvelope event;

        event.eventId = generateId();
        event.eventType = type;
        event.occurredAt = nowUtc();
        event.payload = payload;

        return event;
    }
};