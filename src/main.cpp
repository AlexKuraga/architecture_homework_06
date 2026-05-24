#include <Poco/RandomStream.h>
#include <Poco/DateTimeFormatter.h>
#include <Poco/DigestEngine.h>
#include <Poco/Exception.h>
#include <Poco/JSON/Array.h>
#include <Poco/JSON/Object.h>
#include <Poco/JSON/Parser.h>
#include <Poco/JSON/Stringifier.h>
#include <Poco/Net/HTTPServer.h>
#include <Poco/Net/HTTPRequestHandler.h>
#include <Poco/Net/HTTPRequestHandlerFactory.h>
#include <Poco/Net/HTTPServerParams.h>
#include <Poco/Net/HTTPServerRequest.h>
#include <Poco/Net/HTTPServerResponse.h>
#include <Poco/Net/ServerSocket.h>
#include <Poco/SHA2Engine.h>
#include <Poco/URI.h>
#include <Poco/UUIDGenerator.h>
#include <Poco/Util/ServerApplication.h>
#include <Poco/Data/PostgreSQL/Connector.h>
#include <Poco/Data/Session.h>
#include <Poco/Data/Statement.h>
#include <Poco/Data/RecordSet.h>
#include <Poco/Data/SessionPool.h>
#include <sw/redis++/redis++.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "RedisCache.h"
#include "RabbitMQProducer.h"
#include "EventPublisher.h"

using Poco::JSON::Array;
using Poco::JSON::Object;
using Poco::Net::HTTPRequestHandler;
using Poco::Net::HTTPRequestHandlerFactory;
using Poco::Net::HTTPServerRequest;
using Poco::Net::HTTPServerResponse;
using Poco::Net::HTTPResponse;
using Poco::Data::Session;
using Poco::Data::Statement;

namespace {

std::string makeId() {
    return Poco::UUIDGenerator::defaultGenerator().createRandom().toString();
}

std::string nowIsoUtc() {
    return Poco::DateTimeFormatter::format(Poco::Timestamp(), "%Y-%m-%dT%H:%M:%SZ");
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

bool startsWith(const std::string& value, const std::string& prefix) {
    return value.rfind(prefix, 0) == 0;
}

bool containsSlash(const std::string& value) {
    return value.find('/') != std::string::npos;
}

bool isBlank(const std::string& value) {
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isspace(ch); });
}

std::string maskToLowerPrefix(std::string mask) {
    mask = lower(mask);
    const auto star = mask.find('*');
    if (star != std::string::npos) {
        mask = mask.substr(0, star);
    }
    return mask;
}

bool matchMask(const std::string& value, const std::string& mask) {
    const std::string normalizedValue = lower(value);
    const std::string prefix = maskToLowerPrefix(mask);
    if (prefix.empty()) {
        return true;
    }
    return startsWith(normalizedValue, prefix);
}

std::string sha256Hex(const std::string& value) {
    Poco::SHA2Engine engine(Poco::SHA2Engine::SHA_256);
    engine.update(value);
    return Poco::DigestEngine::digestToHex(engine.digest());
}

std::string randomHex(std::size_t bytes) {
    Poco::RandomInputStream randomStream;
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes * 2);
    for (std::size_t i = 0; i < bytes; ++i) {
        char c = 0;
        randomStream.read(&c, 1);
        const auto b = static_cast<unsigned char>(c);
        out.push_back(hex[(b >> 4) & 0x0f]);
        out.push_back(hex[b & 0x0f]);
    }
    return out;
}

std::size_t decodedBase64Size(const std::string& base64) {
    if (base64.empty()) return 0;
    std::size_t padding = 0;
    if (!base64.empty() && base64.back() == '=') padding++;
    if (base64.size() > 1 && base64[base64.size() - 2] == '=') padding++;
    return (base64.size() * 3) / 4 - padding;
}

bool looksLikeBase64(const std::string& value) {
    if (value.size() % 4 != 0) return false;
    bool padding = false;
    for (char ch : value) {
        const bool valid = std::isalnum(static_cast<unsigned char>(ch)) || ch == '+' || ch == '/' || ch == '=';
        if (!valid) return false;
        if (ch == '=') {
            padding = true;
        } else if (padding) {
            return false;
        }
    }
    return true;
}

Object::Ptr jsonObject() {
    return new Object();
}

Array::Ptr jsonArray() {
    return new Array();
}

std::string toJson(const Poco::JSON::Object::Ptr& object) {
    std::ostringstream out;
    object->stringify(out, 2);
    return out.str();
}

std::string toJson(const Poco::JSON::Array::Ptr& array) {
    std::ostringstream out;
    array->stringify(out, 2);
    return out.str();
}

Object::Ptr errorBody(const std::string& code, const std::string& message, const std::string& details = "") {
    auto body = jsonObject();
    body->set("code", code);
    body->set("message", message);
    if (!details.empty()) {
        body->set("details", details);
    }
    return body;
}

void sendJson(HTTPServerResponse& response, HTTPResponse::HTTPStatus status, const Poco::JSON::Object::Ptr& body) {
    response.setStatusAndReason(status);
    response.setContentType("application/json; charset=utf-8");
    std::ostream& out = response.send();
    out << toJson(body);
}

void sendJson(HTTPServerResponse& response, HTTPResponse::HTTPStatus status, const Poco::JSON::Array::Ptr& body) {
    response.setStatusAndReason(status);
    response.setContentType("application/json; charset=utf-8");
    std::ostream& out = response.send();
    out << toJson(body);
}

void sendError(HTTPServerResponse& response,
               HTTPResponse::HTTPStatus status,
               const std::string& code,
               const std::string& message,
               const std::string& details = "") {
    sendJson(response, status, errorBody(code, message, details));
}

void sendNoContent(HTTPServerResponse& response) {
    response.setStatusAndReason(HTTPResponse::HTTP_NO_CONTENT);
    response.send();
}

bool requireJsonContentType(HTTPServerRequest& request, HTTPServerResponse& response) {
    const std::string contentType = request.getContentType();
    if (!startsWith(contentType, "application/json")) {
        sendError(response,
                  HTTPResponse::HTTP_UNSUPPORTED_MEDIA_TYPE,
                  "UNSUPPORTED_MEDIA_TYPE",
                  "Content-Type must be application/json");
        return false;
    }
    return true;
}

std::optional<Object::Ptr> parseJsonBody(HTTPServerRequest& request, HTTPServerResponse& response) {
    try {
        Poco::JSON::Parser parser;
        const auto result = parser.parse(request.stream());
        auto object = result.extract<Object::Ptr>();
        if (!object) {
            sendError(response, HTTPResponse::HTTP_BAD_REQUEST, "BAD_JSON", "Request body must be a JSON object");
            return std::nullopt;
        }
        return object;
    } catch (const Poco::Exception& ex) {
        sendError(response, HTTPResponse::HTTP_BAD_REQUEST, "BAD_JSON", "Malformed JSON", ex.displayText());
        return std::nullopt;
    } catch (const std::exception& ex) {
        sendError(response, HTTPResponse::HTTP_BAD_REQUEST, "BAD_JSON", "Malformed JSON", ex.what());
        return std::nullopt;
    }
}

std::string requiredString(const Object::Ptr& object, const std::string& key) {
    if (!object->has(key)) {
        throw std::invalid_argument("Missing required field: " + key);
    }
    const std::string value = object->getValue<std::string>(key);
    if (value.empty() || isBlank(value)) {
        throw std::invalid_argument("Field must be non-empty: " + key);
    }
    return value;
}

std::optional<std::string> optionalString(const Object::Ptr& object, const std::string& key) {
    if (!object->has(key) || object->isNull(key)) {
        return std::nullopt;
    }
    return object->getValue<std::string>(key);
}

std::map<std::string, std::string> queryMap(const Poco::URI& uri) {
    std::map<std::string, std::string> result;
    for (const auto& pair : uri.getQueryParameters()) {
        result[pair.first] = pair.second;
    }
    return result;
}

struct User {
    std::string id;
    std::string login;
    std::string passwordSalt;
    std::string passwordHash;
    std::string firstName;
    std::string lastName;
    std::string createdAt;
};

struct Folder {
    std::string id;
    std::string name;
    std::string parentFolderId;
    std::string ownerUserId;
    std::string createdAt;
    
    bool hasParentFolderId() const { return !parentFolderId.empty(); }
};

struct FileEntity {
    std::string id;
    std::string folderId;
    std::string name;
    std::string mediaType;
    std::string contentBase64;
    Poco::UInt64 sizeBytes;
    std::string createdAt;
};

Object::Ptr userToDto(const User& user) {
    auto obj = jsonObject();
    obj->set("id", user.id);
    obj->set("login", user.login);
    obj->set("firstName", user.firstName);
    obj->set("lastName", user.lastName);
    obj->set("createdAt", user.createdAt);
    return obj;
}

Object::Ptr folderToDto(const Folder& folder) {
    auto obj = jsonObject();
    obj->set("id", folder.id);
    obj->set("name", folder.name);
    if (folder.hasParentFolderId()) {
        obj->set("parentFolderId", folder.parentFolderId);
    } else {
        obj->set("parentFolderId", Poco::Dynamic::Var());
    }
    obj->set("ownerUserId", folder.ownerUserId);
    obj->set("createdAt", folder.createdAt);
    return obj;
}

Object::Ptr fileToDto(const FileEntity& file) {
    auto obj = jsonObject();
    obj->set("id", file.id);
    obj->set("folderId", file.folderId);
    obj->set("name", file.name);
    obj->set("mediaType", file.mediaType);
    obj->set("sizeBytes", file.sizeBytes);
    obj->set("contentBase64", file.contentBase64);
    obj->set("createdAt", file.createdAt);
    return obj;
}

class PostgresStore {
public:
    enum class CreateUserResult {
        Created,
        DuplicateLogin
    };

    enum class CreateFolderResult {
        Created,
        InvalidParent,
        DuplicateFolderName
    };

    enum class CreateFileResult {
        Created,
        InvalidFolder,
        DuplicateFileName
    };

    enum class DeleteFolderResult {
        Deleted,
        NotFound,
        NotEmpty
    };

    PostgresStore()
        : pool_("PostgreSQL", connectionString())
    {
    }

    std::string maskToSqlLike(const std::string& mask) const {
        std::string result;
        result.reserve(mask.size() * 2);
        for (char c : mask) {
            switch (c) {
                case '*': result.push_back('%'); break;
                case '?': result.push_back('_'); break;
                case '%':
                case '_':
                case '\\':
                    result.push_back('\\');
                    result.push_back(c);
                    break;
                default:
                    result.push_back(c);
            }
        }
        return result;
    }

    // =====================================================
    // USERS
    // =====================================================

    CreateUserResult createUser(
        const std::string& login,
        const std::string& password,
        const std::string& firstName,
        const std::string& lastName,
        User& created
    ) {
        try {
            Poco::Data::Session session = pool_.get();
            
            std::string loginVal = login;
            std::string firstNameVal = firstName;
            std::string lastNameVal = lastName;
            std::string salt = randomHex(16);
            std::string hash = sha256Hex(password + salt);

            Poco::Data::Statement insert(session);
            insert
                << "INSERT INTO users (login, password_salt, password_hash, first_name, last_name) "
                "VALUES ($1, $2, $3, $4, $5) "
                "RETURNING id::text, login, password_salt, password_hash, first_name, last_name, created_at::text",
                Poco::Data::Keywords::use(loginVal),
                Poco::Data::Keywords::use(salt),
                Poco::Data::Keywords::use(hash),
                Poco::Data::Keywords::use(firstNameVal),
                Poco::Data::Keywords::use(lastNameVal),
                Poco::Data::Keywords::into(created.id),
                Poco::Data::Keywords::into(created.login),
                Poco::Data::Keywords::into(created.passwordSalt),
                Poco::Data::Keywords::into(created.passwordHash),
                Poco::Data::Keywords::into(created.firstName),
                Poco::Data::Keywords::into(created.lastName),
                Poco::Data::Keywords::into(created.createdAt);

            insert.execute();
            return CreateUserResult::Created;
        }
        catch (const Poco::Exception& ex) {
            const std::string text = ex.displayText();
            if (text.find("duplicate key") != std::string::npos ||
                text.find("users_login_key") != std::string::npos) {
                return CreateUserResult::DuplicateLogin;
            }
            throw;
        }
    }

    std::optional<User> findUserByLogin(const std::string& login) {
        Poco::Data::Session session = pool_.get();
        User user;

        std::string loginVal = login;

        Poco::Data::Statement select(session);
        select
            << "SELECT id::text, login, password_salt, password_hash, first_name, last_name, created_at::text "
               "FROM users WHERE login = $1",
            Poco::Data::Keywords::into(user.id),
            Poco::Data::Keywords::into(user.login),
            Poco::Data::Keywords::into(user.passwordSalt),
            Poco::Data::Keywords::into(user.passwordHash),
            Poco::Data::Keywords::into(user.firstName),
            Poco::Data::Keywords::into(user.lastName),
            Poco::Data::Keywords::into(user.createdAt),
            Poco::Data::Keywords::use(loginVal),
            Poco::Data::Keywords::range(0, 1);

        select.execute();
        if (select.rowsExtracted() == 0) {
            return std::nullopt;
        }
        return user;
    }

    std::vector<User> searchUsers(
        const std::optional<std::string>& login,
        const std::optional<std::string>& firstNameMask,
        const std::optional<std::string>& lastNameMask
    ) {
        Poco::Data::Session session = pool_.get();

        std::vector<User> result;

        std::string sql =
            "SELECT id::text, login, password_salt, password_hash, "
            "first_name, last_name, created_at::text "
            "FROM users WHERE 1=1 ";

        std::string loginVal;
        std::string firstNamePattern;
        std::string lastNamePattern;

        int paramNum = 1;

        if (login.has_value()) {
            sql += "AND login = $" + std::to_string(paramNum++) + " ";
            loginVal = *login;
        }

        if (firstNameMask.has_value()) {
            firstNamePattern = maskToSqlLike(*firstNameMask);
            sql += "AND LOWER(first_name) LIKE LOWER($" + std::to_string(paramNum++) + ") ESCAPE '\\' ";
        }

        if (lastNameMask.has_value()) {
            lastNamePattern = maskToSqlLike(*lastNameMask);
            sql += "AND LOWER(last_name) LIKE LOWER($" + std::to_string(paramNum++) + ") ESCAPE '\\' ";
        }

        sql += "ORDER BY login ASC";

        Poco::Data::Statement select(session);

        User user;

        select << sql,
            Poco::Data::Keywords::into(user.id),
            Poco::Data::Keywords::into(user.login),
            Poco::Data::Keywords::into(user.passwordSalt),
            Poco::Data::Keywords::into(user.passwordHash),
            Poco::Data::Keywords::into(user.firstName),
            Poco::Data::Keywords::into(user.lastName),
            Poco::Data::Keywords::into(user.createdAt),
            Poco::Data::Keywords::range(0, 1);

        if (login.has_value()) {
            select, Poco::Data::Keywords::use(loginVal);
        }

        if (firstNameMask.has_value()) {
            select, Poco::Data::Keywords::use(firstNamePattern);
        }

        if (lastNameMask.has_value()) {
            select, Poco::Data::Keywords::use(lastNamePattern);
        }

        while (!select.done()) {
            select.execute();

            if (select.rowsExtracted() > 0) {
                result.push_back(user);
            }
        }

        return result;
    }

    bool verifyPassword(
        const std::string& login,
        const std::string& password,
        User& user
    ) {
        auto found = findUserByLogin(login);
        if (!found.has_value()) return false;
        if (found->passwordHash != sha256Hex(password + found->passwordSalt)) return false;
        user = found.value();
        return true;
    }

    // =====================================================
    // SESSIONS
    // =====================================================

    std::string createSession(const std::string& userId) {
        Poco::Data::Session session = pool_.get();
        std::string tokenVal = randomHex(32);
        std::string userIdVal = userId;

        Poco::Data::Statement insert(session);
        insert
            << "INSERT INTO sessions (token, user_id) VALUES ($1, $2)",
            Poco::Data::Keywords::use(tokenVal),
            Poco::Data::Keywords::use(userIdVal);

        insert.execute();
        return tokenVal;
    }

    std::optional<std::string> userIdByToken(const std::string& token) {
        Poco::Data::Session session = pool_.get();
        std::string userId;
        std::string tokenVal = token;

        Poco::Data::Statement select(session);
        select
            << "SELECT user_id::text FROM sessions WHERE token = $1",
            Poco::Data::Keywords::into(userId),
            Poco::Data::Keywords::use(tokenVal),
            Poco::Data::Keywords::range(0, 1);

        select.execute();
        if (select.rowsExtracted() == 0) {
            return std::nullopt;
        }
        return userId;
    }

    // =====================================================
    // FOLDERS
    // =====================================================

    CreateFolderResult createFolder(
        const std::string& name,
        const std::optional<std::string>& parentFolderId,
        const std::string& ownerUserId,
        Folder& created
    ) {
        try {
            Poco::Data::Session session = pool_.get();

            if (parentFolderId.has_value()) {
                int exists = 0;
                std::string parentIdVal = *parentFolderId;
                std::string ownerVal = ownerUserId;
                Poco::Data::Statement check(session);
                check << "SELECT COUNT(*) FROM folders WHERE id = $1 AND owner_user_id = $2",
                    Poco::Data::Keywords::into(exists),
                    Poco::Data::Keywords::use(parentIdVal),
                    Poco::Data::Keywords::use(ownerVal);
                check.execute();
                if (exists == 0) {
                    return CreateFolderResult::InvalidParent;
                }
            }

            std::string nameVal = name;
            Poco::Nullable<std::string> parentFolderIdVal;

            if (parentFolderId.has_value()) {
                parentFolderIdVal = *parentFolderId;
            }
            std::string ownerUserIdVal = ownerUserId;

            Poco::Data::Statement insert(session);
            insert << R"(
                INSERT INTO folders (name, parent_folder_id, owner_user_id)
                VALUES ($1, $2, $3)
                RETURNING id::text, name, parent_folder_id::text, owner_user_id::text, created_at::text
            )",
            Poco::Data::Keywords::use(nameVal),
            Poco::Data::Keywords::use(parentFolderIdVal),
            Poco::Data::Keywords::use(ownerUserIdVal),
            Poco::Data::Keywords::into(created.id),
            Poco::Data::Keywords::into(created.name),
            Poco::Data::Keywords::into(created.parentFolderId),
            Poco::Data::Keywords::into(created.ownerUserId),
            Poco::Data::Keywords::into(created.createdAt);

            insert.execute();
            return CreateFolderResult::Created;
        }
        catch (const Poco::Exception&) {
            return CreateFolderResult::DuplicateFolderName;
        }
    }

    std::vector<Folder> listFolders(const std::string& ownerUserId) {
        Poco::Data::Session session = pool_.get();
        std::vector<Folder> result;
        std::string ownerVal = ownerUserId;

        Poco::Data::Statement select(session);
        Folder folder;

        select
            << "SELECT id::text, name, parent_folder_id::text, owner_user_id::text, created_at::text "
               "FROM folders WHERE owner_user_id = $1 ORDER BY name",
            Poco::Data::Keywords::into(folder.id),
            Poco::Data::Keywords::into(folder.name),
            Poco::Data::Keywords::into(folder.parentFolderId),
            Poco::Data::Keywords::into(folder.ownerUserId),
            Poco::Data::Keywords::into(folder.createdAt),
            Poco::Data::Keywords::use(ownerVal),
            Poco::Data::Keywords::range(0, 1);

        while (!select.done()) {
            select.execute();

            if (select.rowsExtracted() > 0) {
                result.push_back(folder);
            }
        }

        return result;
    }

    // =====================================================
    // FILES
    // =====================================================

    CreateFileResult createFile(
        const std::string& folderId,
        const std::string& ownerUserId,
        const std::string& name,
        const std::string& mediaType,
        const std::string& contentBase64,
        Poco::UInt64 sizeBytes,
        FileEntity& created
    ) {
        try {
            Poco::Data::Session session = pool_.get();

            int exists = 0;
            std::string folderIdVal = folderId;
            std::string ownerUserIdVal = ownerUserId;
            Poco::Data::Statement check(session);
            check << "SELECT COUNT(*) FROM folders WHERE id = $1 AND owner_user_id = $2",
                Poco::Data::Keywords::into(exists),
                Poco::Data::Keywords::use(folderIdVal),
                Poco::Data::Keywords::use(ownerUserIdVal);
            check.execute();

            if (exists == 0) {
                return CreateFileResult::InvalidFolder;
            }

            std::string nameVal = name;
            std::string mediaTypeVal = mediaType;
            std::string contentBase64Val = contentBase64;

            Poco::Data::Statement insert(session);
            insert << R"(
                INSERT INTO files (folder_id, name, media_type, content_base64, size_bytes)
                VALUES ($1, $2, $3, $4, $5)
                RETURNING id::text, folder_id::text, name, media_type, content_base64, size_bytes, created_at::text
            )",
            Poco::Data::Keywords::use(folderIdVal),
            Poco::Data::Keywords::use(nameVal),
            Poco::Data::Keywords::use(mediaTypeVal),
            Poco::Data::Keywords::use(contentBase64Val),
            Poco::Data::Keywords::use(sizeBytes),
            Poco::Data::Keywords::into(created.id),
            Poco::Data::Keywords::into(created.folderId),
            Poco::Data::Keywords::into(created.name),
            Poco::Data::Keywords::into(created.mediaType),
            Poco::Data::Keywords::into(created.contentBase64),
            Poco::Data::Keywords::into(created.sizeBytes),
            Poco::Data::Keywords::into(created.createdAt);

            insert.execute();
            return CreateFileResult::Created;
        }
        catch (const Poco::Exception& ex) {
            std::cerr << "DB error: " << ex.displayText() << std::endl;
            return CreateFileResult::DuplicateFileName;
        }
    }

    std::optional<FileEntity> getFile(
        const std::string& folderId,
        const std::string& fileName,
        const std::string& ownerUserId
    ) {
        Poco::Data::Session session = pool_.get();
        FileEntity file;

        std::string folderIdVal = folderId;
        std::string fileNameVal = fileName;
        std::string ownerUserIdVal = ownerUserId;

        Poco::Data::Statement select(session);
        select
            << "SELECT f.id::text, f.folder_id::text, f.name, f.media_type, "
               "f.content_base64, f.size_bytes, f.created_at::text "
               "FROM files f JOIN folders fo ON fo.id = f.folder_id "
               "WHERE f.folder_id = $1 AND f.name = $2 AND fo.owner_user_id = $3",
            Poco::Data::Keywords::into(file.id),
            Poco::Data::Keywords::into(file.folderId),
            Poco::Data::Keywords::into(file.name),
            Poco::Data::Keywords::into(file.mediaType),
            Poco::Data::Keywords::into(file.contentBase64),
            Poco::Data::Keywords::into(file.sizeBytes),
            Poco::Data::Keywords::into(file.createdAt),
            Poco::Data::Keywords::use(folderIdVal),
            Poco::Data::Keywords::use(fileNameVal),
            Poco::Data::Keywords::use(ownerUserIdVal),
            Poco::Data::Keywords::range(0, 1);

        select.execute();
        if (select.rowsExtracted() == 0) {
            return std::nullopt;
        }
        return file;
    }

    std::vector<FileEntity> getFilesByName(
        const std::string& ownerUserId,
        const std::string& fileName
    ) {
        Poco::Data::Session session = pool_.get();
        std::vector<FileEntity> result;

        std::string ownerUserIdVal = ownerUserId;
        std::string fileNameVal = fileName;

        Poco::Data::Statement select(session);
        FileEntity file;

        select
            << "SELECT f.id::text, f.folder_id::text, f.name, f.media_type, "
               "f.content_base64, f.size_bytes, f.created_at::text "
               "FROM files f JOIN folders fo ON fo.id = f.folder_id "
               "WHERE fo.owner_user_id = $1 AND f.name = $2 "
               "ORDER BY f.created_at DESC",
            Poco::Data::Keywords::into(file.id),
            Poco::Data::Keywords::into(file.folderId),
            Poco::Data::Keywords::into(file.name),
            Poco::Data::Keywords::into(file.mediaType),
            Poco::Data::Keywords::into(file.contentBase64),
            Poco::Data::Keywords::into(file.sizeBytes),
            Poco::Data::Keywords::into(file.createdAt),
            Poco::Data::Keywords::use(ownerUserIdVal),
            Poco::Data::Keywords::use(fileNameVal),
            Poco::Data::Keywords::range(0, 1);

        while (!select.done()) {
            select.execute();

            if (select.rowsExtracted() > 0) {
                result.push_back(file);
            }
        }
        return result;
    }

    bool deleteFile(
        const std::string& folderId,
        const std::string& fileName,
        const std::string& ownerUserId
    ) {
        Poco::Data::Session session = pool_.get();

        std::string ownerUserIdVal = ownerUserId;
        std::string folderIdVal = folderId;
        std::string fileNameVal = fileName;

        Poco::Data::Statement del(session);
        del << R"(
            DELETE FROM files f
            USING folders fo
            WHERE f.folder_id = fo.id
            AND fo.owner_user_id = $1
            AND f.folder_id = $2
            AND f.name = $3
        )",
        Poco::Data::Keywords::use(ownerUserIdVal),
        Poco::Data::Keywords::use(folderIdVal),
        Poco::Data::Keywords::use(fileNameVal);

        int affected = del.execute();
        return affected > 0;
    }

    DeleteFolderResult deleteFolder(
        const std::string& folderId,
        const std::string& ownerUserId
    ) {
        try {
            Poco::Data::Session session = pool_.get();

            std::string folderIdVal = folderId;
            std::string ownerUserIdVal = ownerUserId;

            Poco::Data::Statement del(session);
            del << "DELETE FROM folders WHERE id = $1 AND owner_user_id = $2",
                Poco::Data::Keywords::use(folderIdVal),
                Poco::Data::Keywords::use(ownerUserIdVal);

            int affected = del.execute();
            if (affected == 0) {
                return DeleteFolderResult::NotFound;
            }
            return DeleteFolderResult::Deleted;
        }
        catch (const Poco::Exception& ex) {
            if (ex.displayText().find("violates foreign key") != std::string::npos) {
                return DeleteFolderResult::NotEmpty;
            }
            throw;
        }
    }

private:
    Poco::Data::SessionPool pool_;

    static std::string connectionString() {
        return "host=postgres port=5432 dbname=file_storage user=postgres password=postgres";
    }
};

class ApiHandler : public HTTPRequestHandler {
public:
    explicit ApiHandler(PostgresStore& store, RedisCache& cache, RabbitMQProducer& producer) 
    : store_(store), cache_(cache), producer_(producer), publisher_(producer_) {}

    void handleRequest(HTTPServerRequest& request, HTTPServerResponse& response) override {
        response.set("Access-Control-Allow-Origin", "*");
        response.set("Access-Control-Allow-Headers", "Authorization, Content-Type");
        response.set("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");

        if (request.getMethod() == "OPTIONS") {
            sendNoContent(response);
            return;
        }

        try {
            Poco::URI uri(request.getURI());
            std::vector<std::string> segments;
            uri.getPathSegments(segments);
            dispatch(request, response, uri, segments);
        } catch (const Poco::Exception& ex) {
            sendError(response, HTTPResponse::HTTP_INTERNAL_SERVER_ERROR, "INTERNAL_ERROR", "Internal server error", ex.displayText());
        } catch (const std::exception& ex) {
            sendError(response, HTTPResponse::HTTP_INTERNAL_SERVER_ERROR, "INTERNAL_ERROR", "Internal server error", ex.what());
        }
    }

private:
    void dispatch(HTTPServerRequest& request,
                  HTTPServerResponse& response,
                  const Poco::URI& uri,
                  const std::vector<std::string>& segments) {
        const std::string method = request.getMethod();

        if (method == "GET" && segments.empty()) {
            auto body = jsonObject();
            body->set("service", "file-storage-api");
            body->set("status", "ok");
            sendJson(response, HTTPResponse::HTTP_OK, body);
            return;
        }

        if (method == "POST" && segments.size() == 1 && segments[0] == "users") {
            createUser(request, response);
            return;
        }

        if (method == "POST" && segments.size() == 2 && segments[0] == "auth" && segments[1] == "login") {
            login(request, response);
            return;
        }

        if (method == "GET" && segments.size() == 1 && segments[0] == "users") {
            searchUsers(request, response, uri);
            return;
        }

        if (method == "POST" && segments.size() == 1 && segments[0] == "folders") {
            createFolder(request, response);
            return;
        }

        if (method == "GET" && segments.size() == 1 && segments[0] == "folders") {
            listFolders(request, response);
            return;
        }

        if (method == "POST" && segments.size() == 3 && segments[0] == "folders" && segments[2] == "files") {
            createFile(request, response, segments[1]);
            return;
        }

        if (method == "GET" && segments.size() == 4 && segments[0] == "folders" && segments[2] == "files") {
            getFile(request, response, segments[1], segments[3]);
            return;
        }

        if (method == "DELETE" && segments.size() == 4 && segments[0] == "folders" && segments[2] == "files") {
            deleteFile(request, response, segments[1], segments[3]);
            return;
        }

        if (method == "DELETE" && segments.size() == 2 && segments[0] == "folders") {
            deleteFolder(request, response, segments[1]);
            return;
        }

        if (method == "GET" && segments.size() == 1 && segments[0] == "files") {
            getFilesByName(request, response, uri);
            return;
        }

        sendError(response, HTTPResponse::HTTP_NOT_FOUND, "NOT_FOUND", "Endpoint not found");
    }

    bool checkLoginRateLimit(
        HTTPServerRequest& request,
        HTTPServerResponse& response
    ) {
        const int LIMIT = 5;
        const int WINDOW_SECONDS = 60;

        const std::string clientIp =
            request.clientAddress().host().toString();

        const std::string key =
            "rate_limit:login:" + clientIp;

        long long current =
            cache_.increment(key);

        if (current == 1) {
            cache_.expire(
                key,
                WINDOW_SECONDS
            );
        }

        long long ttl =
            cache_.ttl(key);

        response.set(
            "X-RateLimit-Limit",
            std::to_string(LIMIT)
        );

        response.set(
            "X-RateLimit-Remaining",
            std::to_string(
                std::max(
                    0LL,
                    static_cast<long long>(LIMIT) - current
                )
            )
        );

        response.set(
            "X-RateLimit-Reset",
            std::to_string(ttl)
        );

        if (current > LIMIT) {

            sendError(
                response,
                HTTPResponse::HTTP_TOO_MANY_REQUESTS,
                "RATE_LIMIT_EXCEEDED",
                "Too many login attempts"
            );

            return false;
        }

        return true;
    }

    void safePublish(const std::string& routingKey, Poco::JSON::Object::Ptr payload) {
        try {
            publisher_.publish(routingKey, payload);
        } catch (const std::exception& e) {
            std::cerr << "[EVENT] Failed to publish " << routingKey << ": " << e.what() << std::endl;
        }
    }

    std::optional<std::string> requireAuth(HTTPServerRequest& request, HTTPServerResponse& response) const {
        const std::string prefix = "Bearer ";
        const std::string header = request.get("Authorization", "");
        if (!startsWith(header, prefix)) {
            response.set("WWW-Authenticate", "Bearer realm=\"file-storage-api\"");
            sendError(response, HTTPResponse::HTTP_UNAUTHORIZED, "UNAUTHORIZED", "Missing bearer token");
            return std::nullopt;
        }
        const std::string token = header.substr(prefix.size());
        const auto userId = store_.userIdByToken(token);
        if (!userId.has_value()) {
            response.set("WWW-Authenticate", "Bearer realm=\"file-storage-api\", error=\"invalid_token\"");
            sendError(response, HTTPResponse::HTTP_UNAUTHORIZED, "UNAUTHORIZED", "Invalid bearer token");
            return std::nullopt;
        }
        return userId;
    }

    void createUser(HTTPServerRequest& request, HTTPServerResponse& response) {
        if (!requireJsonContentType(request, response)) return;
        const auto body = parseJsonBody(request, response);
        if (!body.has_value()) return;
        try {
            const std::string login = requiredString(body.value(), "login");
            const std::string password = requiredString(body.value(), "password");
            const std::string firstName = requiredString(body.value(), "firstName");
            const std::string lastName = requiredString(body.value(), "lastName");
            if (login.size() < 3 || password.size() < 6) {
                sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", "Login must contain at least 3 characters; password must contain at least 6 characters");
                return;
            }
            User user;
            const auto result = store_.createUser(login, password, firstName, lastName, user);
            if (result == PostgresStore::CreateUserResult::DuplicateLogin) {
                sendError(response, HTTPResponse::HTTP_CONFLICT, "DUPLICATE_LOGIN", "User with this login already exists");
                return;
            }
            auto payload = jsonObject();
            payload->set("userId", user.id);
            payload->set("login", user.login);
            payload->set("firstName", user.firstName);
            payload->set("lastName", user.lastName);
            safePublish("user.created", payload);
            response.set("Location", "/users?login=" + login);
            sendJson(response, HTTPResponse::HTTP_CREATED, userToDto(user));
        } catch (const std::invalid_argument& ex) {
            sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", ex.what());
        }
    }

    void login(HTTPServerRequest& request, HTTPServerResponse& response) {
        if (!checkLoginRateLimit(request, response)) {
            return;
        }
        if (!requireJsonContentType(request, response)) return;
        const auto body = parseJsonBody(request, response);
        if (!body.has_value()) return;
        try {
            const std::string loginValue = requiredString(body.value(), "login");
            const std::string password = requiredString(body.value(), "password");
            User user;
            if (!store_.verifyPassword(loginValue, password, user)) {
                response.set("WWW-Authenticate", "Bearer realm=\"file-storage-api\"");
                sendError(response, HTTPResponse::HTTP_UNAUTHORIZED, "BAD_CREDENTIALS", "Invalid login or password");
                return;
            }
            const std::string token = store_.createSession(user.id);
            auto result = jsonObject();
            result->set("accessToken", token);
            result->set("tokenType", "Bearer");
            result->set("user", userToDto(user));
            sendJson(response, HTTPResponse::HTTP_OK, result);
        } catch (const std::invalid_argument& ex) {
            sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", ex.what());
        }
    }

    void searchUsers(HTTPServerRequest& request, HTTPServerResponse& response, const Poco::URI& uri) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;

        const auto query = queryMap(uri);
        std::optional<std::string> loginValue;
        std::optional<std::string> firstNameMask;
        std::optional<std::string> lastNameMask;
        if (query.count("login") != 0) loginValue = query.at("login");
        if (query.count("firstNameMask") != 0) firstNameMask = query.at("firstNameMask");
        if (query.count("lastNameMask") != 0) lastNameMask = query.at("lastNameMask");
        if (!loginValue.has_value() && !firstNameMask.has_value() && !lastNameMask.has_value()) {
            sendError(response, HTTPResponse::HTTP_BAD_REQUEST, "BAD_QUERY", "Use login or firstNameMask/lastNameMask query parameters");
            return;
        }

        auto result = jsonArray();
        for (const auto& user : store_.searchUsers(loginValue, firstNameMask, lastNameMask)) {
            result->add(userToDto(user));
        }
        sendJson(response, HTTPResponse::HTTP_OK, result);
    }

    void createFolder(HTTPServerRequest& request, HTTPServerResponse& response) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;
        if (!requireJsonContentType(request, response)) return;
        const auto body = parseJsonBody(request, response);
        if (!body.has_value()) return;
        try {
            const std::string name = requiredString(body.value(), "name");
            if (containsSlash(name)) {
                sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", "Folder name must not contain '/'");
                return;
            }
            const auto parentFolderId = optionalString(body.value(), "parentFolderId");
            Folder folder;
            const auto result = store_.createFolder(name, parentFolderId, userId.value(), folder);
            if (result == PostgresStore::CreateFolderResult::InvalidParent) {
                sendError(response, HTTPResponse::HTTP_NOT_FOUND, "PARENT_FOLDER_NOT_FOUND", "Parent folder not found");
                return;
            }
            if (result == PostgresStore::CreateFolderResult::DuplicateFolderName) {
                sendError(response, HTTPResponse::HTTP_CONFLICT, "DUPLICATE_FOLDER", "Folder with this name already exists in this parent folder");
                return;
            }
            cache_.del("folders:" + userId.value());
            auto payload = jsonObject();
            payload->set("folderId", folder.id);
            payload->set("name", folder.name);
            payload->set("ownerUserId", folder.ownerUserId);
            if (folder.hasParentFolderId()) {
                payload->set("parentFolderId", folder.parentFolderId);
            }
            safePublish("folder.created", payload);
            response.set("Location", "/folders/" + folder.id);
            sendJson(response, HTTPResponse::HTTP_CREATED, folderToDto(folder));
        } catch (const std::invalid_argument& ex) {
            sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", ex.what());
        }
    }

    void listFolders(HTTPServerRequest& request, HTTPServerResponse& response) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;

        const std::string cacheKey = "folders:" + userId.value();

        if (auto cached = cache_.get(cacheKey)) {
            std::cout << "[CACHE HIT] folders\n";

            response.setStatusAndReason(HTTPResponse::HTTP_OK);
            response.setContentType("application/json; charset=utf-8");
            response.send() << *cached;
            return;
        }

        std::cout << "[CACHE MISS] folders\n";

        auto folders = store_.listFolders(userId.value());

        auto result = jsonArray();

        for (const auto& folder : folders) {
            result->add(folderToDto(folder));
        }

        const std::string json = toJson(result);

        cache_.set(cacheKey, json, 60);

        sendJson(response, HTTPResponse::HTTP_OK, result);
    }

    void createFile(HTTPServerRequest& request, HTTPServerResponse& response, const std::string& folderId) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;
        if (!requireJsonContentType(request, response)) return;
        const auto body = parseJsonBody(request, response);
        if (!body.has_value()) return;
        try {
            const std::string name = requiredString(body.value(), "name");
            const std::string mediaType = requiredString(body.value(), "mediaType");
            const std::string contentBase64 = requiredString(body.value(), "contentBase64");
            if (containsSlash(name)) {
                sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", "File name must not contain '/'");
                return;
            }
            if (!looksLikeBase64(contentBase64)) {
                sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", "contentBase64 is not valid base64 syntax");
                return;
            }
            FileEntity file;
            const auto sizeBytes = static_cast<Poco::UInt64>(decodedBase64Size(contentBase64));
            const auto result = store_.createFile(folderId, userId.value(), name, mediaType, contentBase64, sizeBytes, file);
            if (result == PostgresStore::CreateFileResult::InvalidFolder) {
                sendError(response, HTTPResponse::HTTP_NOT_FOUND, "FOLDER_NOT_FOUND", "Folder not found");
                return;
            }
            if (result == PostgresStore::CreateFileResult::DuplicateFileName) {
                sendError(response, HTTPResponse::HTTP_CONFLICT, "DUPLICATE_FILE", "File with this name already exists in this folder");
                return;
            }
            cache_.del(
                "files:" +
                userId.value() +
                ":" +
                name
            );
            auto payload = jsonObject();
            payload->set("fileId", file.id);
            payload->set("folderId", file.folderId);
            payload->set("name", file.name);
            payload->set("mediaType", file.mediaType);
            payload->set("sizeBytes", file.sizeBytes);
            safePublish("file.created", payload);
            response.set("Location", "/folders/" + folderId + "/files/" + name);
            sendJson(response, HTTPResponse::HTTP_CREATED, fileToDto(file));
        } catch (const std::invalid_argument& ex) {
            sendError(response, HTTPResponse::HTTP_UNPROCESSABLE_ENTITY, "VALIDATION_ERROR", ex.what());
        }
    }

    void getFile(HTTPServerRequest& request, HTTPServerResponse& response, const std::string& folderId, const std::string& fileName) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;
        const auto file = store_.getFile(folderId, fileName, userId.value());
        if (!file.has_value()) {
            sendError(response, HTTPResponse::HTTP_NOT_FOUND, "FILE_NOT_FOUND", "File not found");
            return;
        }
        sendJson(response, HTTPResponse::HTTP_OK, fileToDto(file.value()));
    }

    void getFilesByName(
        HTTPServerRequest& request,
        HTTPServerResponse& response,
        const Poco::URI& uri
    ) {
        const auto userId =
            requireAuth(request, response);

        if (!userId.has_value()) {
            return;
        }

        const auto query =
            queryMap(uri);

        if (query.count("name") == 0 ||
            query.at("name").empty()) {

            sendError(
                response,
                HTTPResponse::HTTP_BAD_REQUEST,
                "BAD_QUERY",
                "Query parameter 'name' is required"
            );

            return;
        }

        const std::string fileName =
            query.at("name");

        const std::string cacheKey =
            "files:" +
            userId.value() +
            ":" +
            fileName;

        auto cachedValue =
            cache_.get(cacheKey);

        if (cachedValue.has_value()) {

            std::cout << "[REDIS] cache hit: "
                    << cacheKey
                    << std::endl;

            response.setStatusAndReason(
                HTTPResponse::HTTP_OK
            );

            response.setContentType(
                "application/json; charset=utf-8"
            );

            std::ostream& out =
                response.send();

            out << cachedValue.value();

            return;
        }

        std::cout << "[REDIS] cache miss: "
                << cacheKey
                << std::endl;

        auto files =
            store_.getFilesByName(
                userId.value(),
                fileName
            );

        auto result = jsonArray();

        for (const auto& file : files) {
            result->add(
                fileToDto(file)
            );
        }

        const std::string json =
            toJson(result);

        cache_.set(
            cacheKey,
            json,
            60
        );

        sendJson(
            response,
            HTTPResponse::HTTP_OK,
            result
        );
    }

    void deleteFile(HTTPServerRequest& request, HTTPServerResponse& response, const std::string& folderId, const std::string& fileName) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;
        if (!store_.deleteFile(folderId, fileName, userId.value())) {
            sendError(response, HTTPResponse::HTTP_NOT_FOUND, "FILE_NOT_FOUND", "File not found");
            return;
        }
        cache_.del(
            "files:" +
            userId.value() +
            ":" +
            fileName
        );
        auto payload = jsonObject();
        payload->set("fileId", fileName);
        payload->set("folderId", folderId);
        safePublish("file.deleted", payload);
        sendNoContent(response);
    }

    void deleteFolder(HTTPServerRequest& request, HTTPServerResponse& response, const std::string& folderId) {
        const auto userId = requireAuth(request, response);
        if (!userId.has_value()) return;
        const auto result = store_.deleteFolder(folderId, userId.value());
        if (result == PostgresStore::DeleteFolderResult::NotFound) {
            sendError(response, HTTPResponse::HTTP_NOT_FOUND, "FOLDER_NOT_FOUND", "Folder not found");
            return;
        }
        if (result == PostgresStore::DeleteFolderResult::NotEmpty) {
            sendError(response, HTTPResponse::HTTP_CONFLICT, "FOLDER_NOT_EMPTY", "Folder contains files or child folders");
            return;
        }
        cache_.del("folders:" + userId.value());
        auto payload = jsonObject();
        payload->set("folderId", folderId);
        safePublish("folder.deleted", payload);
        sendNoContent(response);
    }

    PostgresStore& store_;
    RedisCache& cache_;
    RabbitMQProducer& producer_;
    EventPublisher publisher_;
};

class ApiHandlerFactory : public HTTPRequestHandlerFactory {
public:
    explicit ApiHandlerFactory(PostgresStore& store, RedisCache& cache, RabbitMQProducer& producer) 
        : store_(store), cache_(cache), producer_(producer) {}

    HTTPRequestHandler* createRequestHandler(const HTTPServerRequest&) override {
        return new ApiHandler(store_, cache_, producer_);
    }

private:
    PostgresStore& store_;
    RedisCache& cache_;
    RabbitMQProducer& producer_;
};

class FileStorageApplication : public Poco::Util::ServerApplication {
protected:
    int main(const std::vector<std::string>&) override {
        Poco::Data::PostgreSQL::Connector::registerConnector();
        
        const int port = config().getInt("server.port", envPort());
        Poco::Net::ServerSocket socket(port);
        auto* params = new Poco::Net::HTTPServerParams();
        params->setMaxQueued(100);
        params->setMaxThreads(16);

        Poco::Net::HTTPServer server(new ApiHandlerFactory(store_, cache_, producer_), socket, params);
        server.start();
        logger().information("File Storage API started on port " + std::to_string(port));
        waitForTerminationRequest();
        server.stop();
        return Application::EXIT_OK;
    }

private:
    static int envPort() {
        const char* value = std::getenv("PORT");
        if (!value) return 8080;
        try {
            return std::stoi(value);
        } catch (...) {
            return 8080;
        }
    }

    PostgresStore store_;
    RedisCache cache_;
    RabbitMQProducer producer_;
};

} // namespace

int main(int argc, char** argv) {
    Poco::Data::PostgreSQL::Connector::registerConnector();
    
    FileStorageApplication app;
    return app.run(argc, argv);
}