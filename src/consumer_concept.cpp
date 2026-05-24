#include <SimpleAmqpClient/SimpleAmqpClient.h>
#include <Poco/JSON/Parser.h>
#include <Poco/JSON/Object.h>
#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <memory>

class RabbitMQConsumer {
public:
    RabbitMQConsumer(const std::string& queueName)
        : queueName_(queueName)
    {
        AmqpClient::Channel::OpenOpts opts;
        opts.host = "localhost";
        opts.port = 5672;
        opts.auth = AmqpClient::Channel::OpenOpts::BasicAuth("guest", "guest");

        channel_ = AmqpClient::Channel::Open(opts);
        
        channel_->DeclareQueue(queueName_, false, true, false, false);
        
        channel_->BindQueue(queueName_, "file-storage", routingKeyFromQueue(queueName_));
        
        consumerTag_ = channel_->BasicConsume(queueName_, "", true, false, false, 1);
        
        std::cout << "[Consumer] Listening on queue: " << queueName_ << std::endl;
    }

    void start() {
        while (true) {
            try {
                AmqpClient::Envelope::ptr_t envelope;
                bool ok = channel_->BasicConsumeMessage(consumerTag_, envelope, 5000);
                
                if (ok && envelope) {
                    std::string body = envelope->Message()->Body();
                    std::cout << "=== Message received on " << queueName_ << " ===" << std::endl;
                    std::cout << body << std::endl;
                    std::cout << "=======================================" << std::endl;
                    
                    try {
                        Poco::JSON::Parser parser;
                        auto root = parser.parse(body).extract<Poco::JSON::Object::Ptr>();
                        
                        std::cout << "Event type: " << root->getValue<std::string>("eventType") << std::endl;
                        std::cout << "Event ID:   " << root->getValue<std::string>("eventId") << std::endl;
                        std::cout << "Occurred:   " << root->getValue<std::string>("occurredAt") << std::endl;
                        
                        auto payload = root->getObject("payload");
                        std::cout << "Payload keys: ";
                        for (const auto& key : payload->getNames()) {
                            std::cout << key << " ";
                        }
                        std::cout << std::endl;
                        
                        std::string eventType = root->getValue<std::string>("eventType");
                        
                        if (eventType == "user.created") {
                            std::cout << "  userId:    " << payload->getValue<std::string>("userId") << std::endl;
                            std::cout << "  login:     " << payload->getValue<std::string>("login") << std::endl;
                            std::cout << "  firstName: " << payload->getValue<std::string>("firstName") << std::endl;
                            std::cout << "  lastName:  " << payload->getValue<std::string>("lastName") << std::endl;
                        }
                        else if (eventType == "folder.created") {
                            std::cout << "  folderId:     " << payload->getValue<std::string>("folderId") << std::endl;
                            std::cout << "  name:         " << payload->getValue<std::string>("name") << std::endl;
                            std::cout << "  ownerUserId:  " << payload->getValue<std::string>("ownerUserId") << std::endl;
                        }
                        else if (eventType == "file.created") {
                            std::cout << "  fileId:    " << payload->getValue<std::string>("fileId") << std::endl;
                            std::cout << "  folderId:  " << payload->getValue<std::string>("folderId") << std::endl;
                            std::cout << "  name:      " << payload->getValue<std::string>("name") << std::endl;
                            std::cout << "  mediaType: " << payload->getValue<std::string>("mediaType") << std::endl;
                            std::cout << "  sizeBytes: " << payload->getValue<Poco::UInt64>("sizeBytes") << std::endl;
                        }
                        else if (eventType == "file.deleted") {
                            std::cout << "  fileId:   " << payload->getValue<std::string>("fileId") << std::endl;
                            std::cout << "  folderId: " << payload->getValue<std::string>("folderId") << std::endl;
                        }
                        else if (eventType == "folder.deleted") {
                            std::cout << "  folderId: " << payload->getValue<std::string>("folderId") << std::endl;
                        }
                        
                    } catch (const std::exception& e) {
                        std::cerr << "Failed to parse message: " << e.what() << std::endl;
                    }
                }
            }
            catch (const AmqpClient::ConnectionException& e) {
                std::cerr << "Connection lost: " << e.what() << std::endl;
                std::this_thread::sleep_for(std::chrono::seconds(5));
                reconnect();
            }
            catch (const std::exception& e) {
                std::cerr << "Error: " << e.what() << std::endl;
            }
        }
    }

private:
    void reconnect() {
        try {
            AmqpClient::Channel::OpenOpts opts;
            opts.host = "localhost";
            opts.port = 5672;
            opts.auth = AmqpClient::Channel::OpenOpts::BasicAuth("guest", "guest");
            
            channel_ = AmqpClient::Channel::Open(opts);
            consumerTag_ = channel_->BasicConsume(queueName_, "", true, false, false, 1);
            std::cout << "[Consumer] Reconnected to queue: " << queueName_ << std::endl;
        } catch (...) {
            std::cerr << "Reconnection failed" << std::endl;
        }
    }

    std::string routingKeyFromQueue(const std::string& queue) {
        std::string key = queue;
        size_t pos = key.find(".queue");
        if (pos != std::string::npos) {
            key = key.substr(0, pos);
        }
        return key;
    }

    AmqpClient::Channel::ptr_t channel_;
    std::string queueName_;
    std::string consumerTag_;
};

int main(int argc, char** argv) {
    std::vector<std::string> queues = {
        "user.created.queue",
        "folder.created.queue",
        "file.created.queue",
        "file.deleted.queue",
        "folder.deleted.queue"
    };

    std::vector<std::thread> threads;
    
    for (const auto& queue : queues) {
        threads.emplace_back([queue]() {
            RabbitMQConsumer consumer(queue);
            consumer.start();
        });
    }

    std::cout << "All consumers started. Press Ctrl+C to stop." << std::endl;

    for (auto& t : threads) {
        t.join();
    }

    return 0;
}