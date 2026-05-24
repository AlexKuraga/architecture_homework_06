# Event Catalog

## Общая информация

Все события системы публикуются в RabbitMQ exchange:

```text
file-storage
```

Тип exchange:

```text
topic
```

Формат сериализации сообщений:

```text
JSON
```

Все сообщения используют единый envelope формат.

---

# Общий формат сообщения

Каждое сообщение, отправляемое producer, имеет следующую структуру:

```json
{
  "eventId": "uuid",
  "eventType": "event.name",
  "occurredAt": "2026-05-24T12:00:00Z",
  "version": 1,
  "payload": {

  }
}
```

## Поля envelope

| Поле       | Тип     | Описание                     |
| ---------- | ------- | ---------------------------- |
| eventId    | string  | UUID события                 |
| eventType  | string  | Тип события                  |
| occurredAt | string  | Время создания события в UTC |
| version    | integer | Версия схемы события         |
| payload    | object  | Данные события               |

---

# Event: user.created

## Routing Key

```text
user.created
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "userId": "uuid",
  "login": "string",
  "firstName": "string",
  "lastName": "string"
}
```

## Full Example

```json
{
  "eventId": "4fd3a6e4-3b5d-4d11-9e12-96a12fcb51a1",
  "eventType": "user.created",
  "occurredAt": "2026-05-24T12:00:00Z",
  "version": 1,
  "payload": {
    "userId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21",
    "login": "tim",
    "firstName": "Tim",
    "lastName": "User"
  }
}
```

---

# Event: user.logged_in

## Routing Key

```text
user.logged_in
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "userId": "uuid",
  "login": "string"
}
```

## Full Example

```json
{
  "eventId": "1d2fa0bc-6a4f-48e5-b9b8-41e06dfc7b90",
  "eventType": "user.logged_in",
  "occurredAt": "2026-05-24T12:10:00Z",
  "version": 1,
  "payload": {
    "userId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21",
    "login": "tim"
  }
}
```

---

# Event: folder.created

## Routing Key

```text
folder.created
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "folderId": "uuid",
  "ownerUserId": "uuid",
  "name": "string",
  "parentFolderId": "uuid | null"
}
```

## Full Example

```json
{
  "eventId": "c3e1c9a0-48d5-4d54-91b2-1dbe5d78c90f",
  "eventType": "folder.created",
  "occurredAt": "2026-05-24T12:20:00Z",
  "version": 1,
  "payload": {
    "folderId": "9c2f67de-11f4-42a5-a97d-c0db38bcb734",
    "ownerUserId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21",
    "name": "Documents",
    "parentFolderId": null
  }
}
```

---

# Event: folder.deleted

## Routing Key

```text
folder.deleted
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "folderId": "uuid",
  "ownerUserId": "uuid"
}
```

## Full Example

```json
{
  "eventId": "fc6e9378-7e6f-4dc8-bf8f-1e0d5eaa3f11",
  "eventType": "folder.deleted",
  "occurredAt": "2026-05-24T12:30:00Z",
  "version": 1,
  "payload": {
    "folderId": "9c2f67de-11f4-42a5-a97d-c0db38bcb734",
    "ownerUserId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21"
  }
}
```

---

# Event: file.created

## Routing Key

```text
file.created
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "fileId": "uuid",
  "folderId": "uuid",
  "ownerUserId": "uuid",
  "name": "string",
  "mediaType": "string",
  "sizeBytes": "integer"
}
```

## Full Example

```json
{
  "eventId": "2a63eb87-2e1f-4a32-9af6-cd7e2a5b7c31",
  "eventType": "file.created",
  "occurredAt": "2026-05-24T12:40:00Z",
  "version": 1,
  "payload": {
    "fileId": "2f3f7db2-9d57-49f7-89c6-56cb16d4fa77",
    "folderId": "9c2f67de-11f4-42a5-a97d-c0db38bcb734",
    "ownerUserId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21",
    "name": "notes.txt",
    "mediaType": "text/plain",
    "sizeBytes": 1024
  }
}
```

---

# Event: file.deleted

## Routing Key

```text
file.deleted
```

## Producer

API Service

## Consumers

* Audit Consumer

## Payload Structure

```json
{
  "folderId": "uuid",
  "ownerUserId": "uuid",
  "name": "string"
}
```

## Full Example

```json
{
  "eventId": "dbfc7134-8459-4c5d-9257-6d0fd9180a12",
  "eventType": "file.deleted",
  "occurredAt": "2026-05-24T12:50:00Z",
  "version": 1,
  "payload": {
    "folderId": "9c2f67de-11f4-42a5-a97d-c0db38bcb734",
    "ownerUserId": "5d8c3b12-f01e-4c83-8af5-91832d6d7a21",
    "name": "notes.txt"
  }
}
```

---

# Delivery Guarantees

Для всех событий используется модель доставки:

```text
at-least-once
```
