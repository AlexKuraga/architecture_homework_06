#pragma once

#include "RabbitMQProducer.h"
#include "EventFactory.h"
#include "EventSerializer.h"

class EventPublisher {
public:

    explicit EventPublisher(
        RabbitMQProducer& producer
    )
        : producer_(producer)
    {
    }

    void publish(
        const std::string& routingKey,
        Poco::JSON::Object::Ptr payload
    ) {
        auto event =
            EventFactory::create(
                routingKey,
                payload
            );

        producer_.publish(
            routingKey,
            EventSerializer::serialize(event)
        );
    }

private:
    RabbitMQProducer& producer_;
};