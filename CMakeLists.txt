cmake_minimum_required(VERSION 3.16)

project(poco_file_storage_api LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH} /usr/local)

find_package(Poco REQUIRED
    Foundation
    Util
    Net
    JSON
    Data
)

find_package(PostgreSQL REQUIRED)

find_package(redis++ REQUIRED)

find_path(SIMPLEAMQPCLIENT_INCLUDE_DIR
    NAMES SimpleAmqpClient/SimpleAmqpClient.h
    PATHS 
        /usr/local/include
        /usr/include
    REQUIRED
)

find_library(SIMPLEAMQPCLIENT_LIBRARY
    NAMES SimpleAmqpClient
    PATHS 
        /usr/local/lib
        /usr/lib
    REQUIRED
)

message(STATUS "SimpleAmqpClient include: ${SIMPLEAMQPCLIENT_INCLUDE_DIR}")
message(STATUS "SimpleAmqpClient library: ${SIMPLEAMQPCLIENT_LIBRARY}")

add_executable(file_storage_api
    src/main.cpp
    src/RedisCache.cpp
    src/RabbitMQProducer.cpp
)

target_include_directories(file_storage_api PRIVATE
    ${PostgreSQL_INCLUDE_DIRS}
    ${SIMPLEAMQPCLIENT_INCLUDE_DIR}
    ${REDIS_PLUS_PLUS_INCLUDE_DIR}
)

target_link_libraries(file_storage_api PRIVATE
    Poco::Foundation
    Poco::Util
    Poco::Net
    Poco::JSON
    Poco::Data
    ${PostgreSQL_LIBRARIES}
    PocoDataPostgreSQL
    redis++::redis++
    ${SIMPLEAMQPCLIENT_LIBRARY}
    rabbitmq
)

target_compile_options(file_storage_api PRIVATE
    -Wpedantic
)