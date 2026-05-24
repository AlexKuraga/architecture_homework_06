# File Storage API на C++ / Poco

Учебный REST API сервис для хранения пользователей, папок и файлов.
Проект реализован на C++17 с использованием Poco HTTPServer, PostgreSQL, Redis и RabbitMQ.

## Лабораторная работа №6

В рамках данной версии проекта была реализована Event-Driven архитектура с использованием RabbitMQ broker и асинхронной обработки событий.

---

## Реализованные требования

| Требование | Реализация |
|---|---|
| Создание нового пользователя | `POST /users` |
| Поиск пользователя по логину | `GET /users?login=alice` |
| Поиск пользователя по маске имени и фамилии | `GET /users?firstNameMask=Ali*&lastNameMask=Iva*` |
| Аутентификация | `POST /auth/login` (Bearer token + rate limiting через Redis) |
| Создание новой папки | `POST /folders` |
| Получение списка папок | `GET /folders` (Redis cache) |
| Создание файла | `POST /folders/{folderId}/files` |
| Получение файла по имени | `GET /folders/{folderId}/files/{fileName}` |
| Поиск файлов по имени | `GET /files?name=...` (Redis cache) |
| Удаление файла | `DELETE /folders/{folderId}/files/{fileName}` |
| Удаление папки | `DELETE /folders/{folderId}` |
| Защищенные endpoints | все кроме `/users`, `/auth/login`, `/` |
| OpenAPI | `openapi.yaml` |
| Docker | `Dockerfile`, `docker-compose.yaml` |
| schema | SQL схема БД |
| data | тестовые данные |
| queries | SQL запросы |
| optimization | описание оптимизаций |

---

## Архитектура

Проект построен вокруг одного файла `main.cpp`, но логически разделён на слои:

- `PostgresStore` — работа с PostgreSQL (users, folders, files, sessions)
- `RedisCache` — кэширование и rate limiting
- `ApiHandler` — маршрутизация HTTP запросов
- `ApiHandlerFactory` — фабрика Poco HTTP сервера
- DTO-функции (`userToDto`, `folderToDto`, `fileToDto`)

Сервер использует многопоточную модель Poco HTTPServer.

---

## Кэширование (Redis)

Используется Redis для ускорения часто запрашиваемых данных:

- `folders:{userId}` — список папок пользователя (TTL 60 сек)
- `files:{userId}:{fileName}` — поиск файлов по имени (TTL 60 сек)

Кэш инвалидируется при изменении данных:
- создание папки → `cache.del(folders:{userId})`
- создание/удаление файла → удаление соответствующего ключа

---

## Rate limiting

Ограничение логина реализовано через Redis:

- ключ: `rate_limit:login:{ip}`
- лимит: 5 запросов в 60 секунд
- используется `INCR + EXPIRE`

При превышении лимита возвращается:
`429 Too Many Requests`

---

## Модель данных

### User

```json
{
  "id": "uuid",
  "login": "alice",
  "firstName": "Alice",
  "lastName": "Ivanova",
  "createdAt": "2026-05-24T10:00:00Z"
}
```

Пароли хранятся как `salt + sha256(password + salt)`.

---

## Структура базы данных

### users

| Поле | Тип |
|---|---|
| id | UUID |
| login | TEXT |
| password_salt | TEXT |
| password_hash | TEXT |
| first_name | TEXT |
| last_name | TEXT |
| created_at | TIMESTAMPTZ |

---

### sessions

| Поле | Тип |
|---|---|
| token | TEXT |
| user_id | UUID |
| created_at | TIMESTAMPTZ |

---

### folders

| Поле | Тип |
|---|---|
| id | UUID |
| name | TEXT |
| parent_folder_id | UUID |
| owner_user_id | UUID |
| created_at | TIMESTAMPTZ |

---

### files

| Поле | Тип |
|---|---|
| id | UUID |
| folder_id | UUID |
| name | TEXT |
| media_type | TEXT |
| content_base64 | TEXT |
| size_bytes | BIGINT |
| created_at | TIMESTAMPTZ |

---

# Индексы

В проекте используются индексы для ускорения поиска и JOIN операций.

| Индекс | Назначение |
|---|---|
| idx_folders_owner | поиск папок пользователя |
| idx_folders_parent | поиск дочерних папок |
| idx_files_folder | поиск файлов папки |
| idx_files_folder_name | поиск файла по имени внутри папки |
| idx_users_first_name_prefix | поиск пользователей по маске имени |
| idx_users_last_name_prefix | поиск пользователей по маске фамилии |

---

# Реализованные события

| Event          | Routing Key      |
| -------------- | ---------------- |
| User Created   | `user.created`   |
| User Logged In | `user.logged_in` |
| Folder Created | `folder.created` |
| Folder Deleted | `folder.deleted` |
| File Created   | `file.created`   |
| File Deleted   | `file.deleted`   |

Все события публикуются в RabbitMQ exchange:

```text
file-storage
```

Тип exchange:

```text
topic
```

---

# Архитектура системы

Система состоит из следующих компонентов:

## API Service

Основной backend сервис:

* принимает HTTP запросы;
* выполняет бизнес-логику;
* работает с PostgreSQL;
* публикует события в RabbitMQ.

API сервис является producer событий.

---

## RabbitMQ

RabbitMQ используется как центральный broker сообщений.

Через RabbitMQ выполняется:

* маршрутизация событий;
* доставка сообщений consumer сервисам;
* асинхронное взаимодействие компонентов.

---

## Event Consumer

Consumer подписывается на очереди RabbitMQ и получает события системы.

Consumer:

* выводит события в лог;
* подтверждает обработку через ACK;
* демонстрирует Event-Driven flow.

---

# Event Flow

После выполнения command API:

1. сохраняет данные в PostgreSQL;
2. создает event;
3. публикует event в RabbitMQ;
4. consumer получает сообщение;
5. consumer обрабатывает событие.

Общий поток:

```text
Client
    ↓
REST API
    ↓
PostgreSQL
    ↓
RabbitMQ Producer
    ↓
RabbitMQ Exchange
    ↓
RabbitMQ Queue
    ↓
Event Consumer
```

---

# CQRS

В проекте применяется паттерн CQRS.

Commands изменяют состояние системы:

* создание пользователя;
* логин;
* создание папки;
* создание файла;
* удаление файла;
* удаление папки.

Queries используются только для чтения данных:

* поиск пользователей;
* получение папок;
* получение файлов;
* поиск файлов.

После выполнения command API публикует domain event.

---

# Формат событий

Все события используют единый JSON envelope.

Пример сообщения:

```json
{
  "eventId": "uuid",
  "eventType": "user.created",
  "occurredAt": "2026-05-24T12:00:00Z",
  "version": 1,
  "payload": {
    "userId": "uuid",
    "login": "alice"
  }
}
```

---

# Гарантии доставки сообщений

Используется модель доставки:

```text
at-least-once
```

---

## HTTP статус-коды

| Код | Сценарий |
|---|---|
| `200 OK` | успешное чтение, поиск, логин |
| `201 Created` | создание пользователя, папки или файла |
| `204 No Content` | успешное удаление |
| `400 Bad Request` | некорректный query string или malformed JSON |
| `401 Unauthorized` | отсутствует или неверен bearer token |
| `404 Not Found` | ресурс не найден или недоступен текущему пользователю |
| `409 Conflict` | дубликат login/folder/file или попытка удалить непустую папку |
| `415 Unsupported Media Type` | тело запроса не `application/json` |
| `422 Unprocessable Entity` | JSON корректный, но нарушены доменные ограничения |
| `429` | rate limit превышен |

## Запуск через Docker Compose

```bash
docker compose up --build
```

После запуска:

- API: <http://localhost:8080>
- Swagger UI: <http://localhost:8081>
- Redis: <http://localhost:6379/>
- PostgreSQL: <http://localhost:5432/>

## Примеры curl

### 0. Проверка базы данных

```bash
if [[ "$USER_COUNT" -lt 10 ]]; then
  echo "[FAIL] users table has less than 10 rows"
  exit 1
fi

if [[ "$FOLDER_COUNT" -lt 10 ]]; then
  echo "[FAIL] folders table has less than 10 rows"
  exit 1
fi

if [[ "$FILE_COUNT" -lt 10 ]]; then
  echo "[FAIL] files table has less than 10 rows"
  exit 1
fi
```

### 1. Создать пользователя

```bash
curl -i -X POST http://localhost:8080/users \
  -H 'Content-Type: application/json' \
  -d '{"login":"alice","password":"S3cret123","firstName":"Alice","lastName":"Ivanova"}'
```

Ожидаемый статус: `201 Created`.

### 2. Получить bearer token

```bash
TOKEN=$(curl -s -X POST http://localhost:8080/auth/login \
  -H 'Content-Type: application/json' \
  -d '{"login":"alice","password":"S3cret123"}' | jq -r .accessToken)
```

Ожидаемый статус: `200 OK`.

### 3. Найти пользователя по логину

```bash
curl -i "http://localhost:8080/users?login=alice" \
  -H "Authorization: Bearer $TOKEN"
```

### 4. Создать папку

```bash
FOLDER_ID=$(curl -s -X POST http://localhost:8080/folders \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"docs","parentFolderId":null}' | jq -r .id)
```

### 5. Получить список папок

```bash
curl -i http://localhost:8080/folders \
  -H "Authorization: Bearer $TOKEN"
```

### 6. Создать файл в папке

```bash
curl -i -X POST "http://localhost:8080/folders/$FOLDER_ID/files" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"report.txt","mediaType":"text/plain","contentBase64":"SGVsbG8="}'
```

### 7. Получить файл по имени в папке

```bash
curl -i "http://localhost:8080/folders/$FOLDER_ID/files/report.txt" \
  -H "Authorization: Bearer $TOKEN"
```

### 8. Найти файл только по имени

```bash
curl -i "http://localhost:8080/files?name=report.txt" \
  -H "Authorization: Bearer $TOKEN"
```

### 9. Удалить файл

```bash
curl -i -X DELETE "http://localhost:8080/folders/$FOLDER_ID/files/report.txt" \
  -H "Authorization: Bearer $TOKEN"
```

Ожидаемый статус: `204 No Content`.

### 10. Удалить папку

```bash
curl -i -X DELETE "http://localhost:8080/folders/$FOLDER_ID" \
  -H "Authorization: Bearer $TOKEN"
```

Ожидаемый статус: `204 No Content`.

### 11. Проверка Redis cache

Этот тест проверяет базовую работу Redis-кэширования для списка папок пользователя.  
Первый запрос выполняется “вхолостую” — данные берутся из PostgreSQL и записываются в Redis.  
Второй запрос должен уже читаться из кэша, но при этом API-ответ остаётся корректным (200 OK).

```bash
echo "Testing Redis cache..."

status=$(curl -s -o /tmp/cache1.json -w '%{http_code}' \
  "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN")

require_status 200 "$status" "cache request #1"

status=$(curl -s -o /tmp/cache2.json -w '%{http_code}' \
  "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN")

require_status 200 "$status" "cache request #2"
```

---

### 12. Проверка наличия ключа в Redis и TTL

Этот тест проверяет, что кэш реально записался в Redis и имеет корректное время жизни (TTL).  
TTL должен быть положительным, что означает ограниченное время хранения кэша.

```bash
CACHE_KEYS=$(docker exec file_storage_redis redis-cli KEYS "*")

echo "$CACHE_KEYS"

echo "$CACHE_KEYS" | grep -q "folders:"

echo "[OK] Redis cache key exists"

CACHE_KEY=$(docker exec file_storage_redis redis-cli KEYS "folders:*" | head -n 1)

TTL_VALUE=$(docker exec file_storage_redis redis-cli TTL "$CACHE_KEY")

echo "TTL = $TTL_VALUE"

if [[ "$TTL_VALUE" -le 0 ]]; then
  echo "[FAIL] cache TTL invalid"
  exit 1
fi

echo "[OK] cache TTL works"
```

---

### 13. Проверка rate limiting на login

Этот тест проверяет защиту от brute-force атак на endpoint `/auth/login`.  
При превышении допустимого количества запросов сервер должен вернуть `429 Too Many Requests`.

```bash
echo "Testing rate limiting..."

RATE_LIMIT_HIT=0

for i in {1..10}; do

  status=$(curl -s -o /tmp/rate_limit.json -w '%{http_code}' \
    -X POST "$BASE_URL/auth/login" \
    -H 'Content-Type: application/json' \
    -d "{\"login\":\"$LOGIN\",\"password\":\"$PASSWORD\"}")

  echo "Attempt $i -> HTTP $status"

  if [[ "$status" == "429" ]]; then
    RATE_LIMIT_HIT=1
    break
  fi

done

if [[ "$RATE_LIMIT_HIT" != "1" ]]; then
  echo "[FAIL] rate limiting did not trigger"
  exit 1
fi

echo "[OK] rate limiting works"
```

## Негативные сценарии

```bash
# Нет токена: 401
curl -i http://localhost:8080/folders

# Дублирующийся login: 409
curl -i -X POST http://localhost:8080/users \
  -H 'Content-Type: application/json' \
  -d '{"login":"alice","password":"S3cret123","firstName":"Alice","lastName":"Ivanova"}'

# Неверный Content-Type: 415
curl -i -X POST http://localhost:8080/users \
  -H 'Content-Type: text/plain' \
  -d 'not-json'

# Невалидный base64: 422
curl -i -X POST "http://localhost:8080/folders/$FOLDER_ID/files" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"bad.txt","mediaType":"text/plain","contentBase64":"%%%"}'
```

## Автоматический smoke-тест

После запуска сервиса:

```bash
./tests/smoke.sh
```

Скрипт проверяет успешный сценарий и несколько ошибок: отсутствие токена, дубликат пользователя, неверный base64, удаление непустой папки.

---