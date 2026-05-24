#!/usr/bin/env bash
set -euo pipefail

BASE_URL="${BASE_URL:-http://localhost:8080}"
LOGIN="alice_$RANDOM"
PASSWORD="S3cret123"

require_status() {
  local expected="$1"
  local actual="$2"
  local label="$3"
  if [[ "$actual" != "$expected" ]]; then
    echo "[FAIL] $label: expected HTTP $expected, got $actual" >&2
    exit 1
  fi
  echo "[OK] $label -> HTTP $actual"
}

extract_json_field() {
  local field="$1"
  python -c "import json,sys; print(json.load(sys.stdin)['$field'])"
}

echo "Checking PostgreSQL data..."

USER_COUNT=$(docker exec file_storage_postgres psql -U postgres -d file_storage -t -c "SELECT COUNT(*) FROM users;" | xargs)
FOLDER_COUNT=$(docker exec file_storage_postgres psql -U postgres -d file_storage -t -c "SELECT COUNT(*) FROM folders;" | xargs)
FILE_COUNT=$(docker exec file_storage_postgres psql -U postgres -d file_storage -t -c "SELECT COUNT(*) FROM files;" | xargs)

echo "Users in DB:   $USER_COUNT"
echo "Folders in DB: $FOLDER_COUNT"
echo "Files in DB:   $FILE_COUNT"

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

echo "[OK] PostgreSQL contains expected data"

echo "Testing $BASE_URL"

status=$(curl -s -o /tmp/register.json -w '%{http_code}' -X POST "$BASE_URL/users" \
  -H 'Content-Type: application/json' \
  -d "{\"login\":\"$LOGIN\",\"password\":\"$PASSWORD\",\"firstName\":\"Alice\",\"lastName\":\"Ivanova\"}")
require_status 201 "$status" "create user"

status=$(curl -s -o /tmp/duplicate.json -w '%{http_code}' -X POST "$BASE_URL/users" \
  -H 'Content-Type: application/json' \
  -d "{\"login\":\"$LOGIN\",\"password\":\"$PASSWORD\",\"firstName\":\"Alice\",\"lastName\":\"Ivanova\"}")
require_status 409 "$status" "duplicate user"

status=$(curl -s -o /tmp/login.json -w '%{http_code}' -X POST "$BASE_URL/auth/login" \
  -H 'Content-Type: application/json' \
  -d "{\"login\":\"$LOGIN\",\"password\":\"$PASSWORD\"}")
require_status 200 "$status" "login"
TOKEN=$(extract_json_field accessToken < /tmp/login.json)

status=$(curl -s -o /tmp/no_auth.json -w '%{http_code}' "$BASE_URL/folders")
require_status 401 "$status" "protected endpoint without token"

status=$(curl -s -o /tmp/search_login.json -w '%{http_code}' "$BASE_URL/users?login=$LOGIN" \
  -H "Authorization: Bearer $TOKEN")
require_status 200 "$status" "search user by login"

status=$(curl -s -o /tmp/folder.json -w '%{http_code}' -X POST "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"another_laboratorn","parentFolderId":null}')
require_status 201 "$status" "create folder"
FOLDER_ID=$(extract_json_field id < /tmp/folder.json)

status=$(curl -s -o /tmp/folders.json -w '%{http_code}' "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN")
require_status 200 "$status" "list folders"

status=$(curl -s -o /tmp/file.json -w '%{http_code}' -X POST "$BASE_URL/folders/$FOLDER_ID/files" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"report.txt","mediaType":"text/plain","contentBase64":"SGVsbG8="}')
require_status 201 "$status" "create file"

status=$(curl -s -o /tmp/bad_file.json -w '%{http_code}' -X POST "$BASE_URL/folders/$FOLDER_ID/files" \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -d '{"name":"bad.txt","mediaType":"text/plain","contentBase64":"%%%"}')
require_status 422 "$status" "reject invalid base64"

status=$(curl -s -o /tmp/read_file.json -w '%{http_code}' "$BASE_URL/folders/$FOLDER_ID/files/report.txt" \
  -H "Authorization: Bearer $TOKEN")
require_status 200 "$status" "get file by folder and name"

status=$(curl -s -o /tmp/search_file.json -w '%{http_code}' "$BASE_URL/files?name=report.txt" \
  -H "Authorization: Bearer $TOKEN")
require_status 200 "$status" "search file by name"

status=$(curl -s -o /tmp/non_empty_folder.json -w '%{http_code}' -X DELETE "$BASE_URL/folders/$FOLDER_ID" \
  -H "Authorization: Bearer $TOKEN")
require_status 409 "$status" "reject non-empty folder delete"

status=$(curl -s -o /tmp/delete_file.json -w '%{http_code}' -X DELETE "$BASE_URL/folders/$FOLDER_ID/files/report.txt" \
  -H "Authorization: Bearer $TOKEN")
require_status 204 "$status" "delete file"

status=$(curl -s -o /tmp/delete_folder.json -w '%{http_code}' -X DELETE "$BASE_URL/folders/$FOLDER_ID" \
  -H "Authorization: Bearer $TOKEN")
require_status 204 "$status" "delete folder"

echo "Smoke test completed successfully."

echo "Testing Redis cache..."

status=$(curl -s -o /tmp/cache1.json -w '%{http_code}' \
  "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN")

require_status 200 "$status" "cache request #1"

status=$(curl -s -o /tmp/cache2.json -w '%{http_code}' \
  "$BASE_URL/folders" \
  -H "Authorization: Bearer $TOKEN")

require_status 200 "$status" "cache request #2"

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

echo "Testing rate limiting..."

RATE_LIMIT_HIT=0

for i in {1..20}; do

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