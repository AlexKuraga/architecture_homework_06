#!/bin/sh

until curl -s -u guest:guest http://localhost:15672/api/overview > /dev/null 2>&1; do
    sleep 2
done

rabbitmqadmin -u guest -p guest declare exchange name=file-storage type=topic durable=true

rabbitmqadmin -u guest -p guest declare queue name=user.created.queue durable=true
rabbitmqadmin -u guest -p guest declare binding source=file-storage destination=user.created.queue routing_key=user.created

rabbitmqadmin -u guest -p guest declare queue name=folder.created.queue durable=true
rabbitmqadmin -u guest -p guest declare binding source=file-storage destination=folder.created.queue routing_key=folder.created

rabbitmqadmin -u guest -p guest declare queue name=file.created.queue durable=true
rabbitmqadmin -u guest -p guest declare binding source=file-storage destination=file.created.queue routing_key=file.created

rabbitmqadmin -u guest -p guest declare queue name=file.deleted.queue durable=true
rabbitmqadmin -u guest -p guest declare binding source=file-storage destination=file.deleted.queue routing_key=file.deleted

rabbitmqadmin -u guest -p guest declare queue name=folder.deleted.queue durable=true
rabbitmqadmin -u guest -p guest declare binding source=file-storage destination=folder.deleted.queue routing_key=folder.deleted