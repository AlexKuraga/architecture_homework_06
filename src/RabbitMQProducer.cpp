#include "RabbitMQProducer.h"
#include <thread>
#include <chrono>
#include <iostream>

RabbitMQProducer::RabbitMQProducer() {
    AmqpClient::Channel::OpenOpts opts;
    opts.host = "rabbitmq";
    opts.port = 5672;
    opts.auth = AmqpClient::Channel::OpenOpts::BasicAuth("guest", "guest");

    const int maxRetries = 15;
    const int delaySeconds = 2;

    for (int attempt = 1; attempt <= maxRetries; ++attempt) {
        try {
            std::cout << "[RabbitMQ] Connecting, attempt " << attempt << "/" << maxRetries << "..." << std::endl;
            
            channel_ = AmqpClient::Channel::Open(opts);
            
            std::cout << "[RabbitMQ] Connected successfully" << std::endl;
            return;
        }
        catch (const std::exception& e) {
            std::cerr << "[RabbitMQ] Attempt " << attempt 
                      << "/" << maxRetries << " failed: " 
                      << e.what() << std::endl;
            if (attempt == maxRetries) throw;
            std::this_thread::sleep_for(std::chrono::seconds(delaySeconds));
        }
    }
}

void RabbitMQProducer::publish(
    const std::string& routingKey,
    const std::string& message
) {
    AmqpClient::BasicMessage::ptr_t msg =
        AmqpClient::BasicMessage::Create(message);

    msg->DeliveryMode(AmqpClient::BasicMessage::dm_persistent);

    channel_->BasicPublish(
        exchange_,
        routingKey,
        msg
    );
}