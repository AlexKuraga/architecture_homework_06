#pragma once

#include <SimpleAmqpClient/SimpleAmqpClient.h>
#include <string>

class RabbitMQProducer {
public:
    RabbitMQProducer();
    ~RabbitMQProducer() = default;

    void publish(
        const std::string& routingKey,
        const std::string& message
    );

private:
    AmqpClient::Channel::ptr_t channel_;
    const std::string exchange_ = "file-storage";
};