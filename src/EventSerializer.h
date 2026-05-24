#pragma once

#include "EventEnvelope.h"

#include <Poco/JSON/Stringifier.h>
#include <sstream>

class EventSerializer {
public:
    static std::string serialize(
        const EventEnvelope& event
    ) {
        Poco::JSON::Object root;

        root.set("eventId", event.eventId);
        root.set("eventType", event.eventType);
        root.set("occurredAt", event.occurredAt);
        root.set("version", event.version);
        root.set("payload", event.payload);

        std::ostringstream out;
        root.stringify(out);

        return out.str();
    }
};