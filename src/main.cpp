#include "auth.h"
#include "dara_admin.h"
#include "mob_catalog.h"
#include "quest.h"
#include "quest_x_admin_controller.h"
#include "quest_x_admin_service.h"
#include "quest_x_json.h"
#include "quest_x_player.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <cppconn/datatype.h>
#include <cppconn/exception.h>
#include <cppconn/resultset.h>
#include <cppconn/resultset_metadata.h>
#include <cppconn/statement.h>
#include <mysql_driver.h>

#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using Response = http::response<http::string_body>;

std::mutex log_mutex;

template <typename... Parts>
void log(bool error, const Parts&... parts)
{
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&time, &utc);
    const std::lock_guard<std::mutex> lock(log_mutex);
    auto& output = std::cerr;
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ")
           << (error ? " ERROR: " : " INFO: ");
    (output << ... << parts) << std::endl;
}

void json_string(std::ostream& output, std::string_view value, bool binary = false)
{
    constexpr char hex[] = "0123456789abcdef";
    output << '"';
    if (binary) {
        output << "0x";
    }
    for (unsigned char byte : value) {
        if (binary) {
            output << hex[byte >> 4] << hex[byte & 15];
        } else if (byte == '"' || byte == '\\') {
            output << '\\' << static_cast<char>(byte);
        } else if (byte < 0x20) {
            output << "\\u00" << hex[byte >> 4] << hex[byte & 15];
        } else {
            output << static_cast<char>(byte);
        }
    }
    output << '"';
}

bool binary_column(int type)
{
    return type == sql::DataType::BINARY || type == sql::DataType::VARBINARY ||
           type == sql::DataType::LONGVARBINARY || type == sql::DataType::GEOMETRY;
}

unsigned write_rows(std::ostream& json, sql::ResultSet& result)
{
    auto* metadata = result.getMetaData();
    const auto columns = metadata->getColumnCount();
    json << '[';
    unsigned rows = 0;
    while (result.next()) {
        if (rows++ > 0) {
            json << ',';
        }
        json << "\n  {";
        for (unsigned column = 1; column <= columns; ++column) {
            if (column > 1) {
                json << ',';
            }
            json_string(json, metadata->getColumnLabel(column).asStdString());
            json << ':';
            if (result.isNull(column)) {
                json << "null";
            } else {
                json_string(json, result.getString(column).asStdString(),
                            binary_column(metadata->getColumnType(column)));
            }
        }
        json << '}';
    }
    if (rows > 0) {
        json << '\n';
    }
    json << ']';
    return rows;
}

const char* mysql_error_description(int code)
{
    switch (code) {
        case 1045: return "authentication or account host denied";
        case 1044: return "database access denied";
        case 1142:
        case 1143:
        case 1227: return "insufficient SQL privileges";
        case 1370: return "stored routine access denied (check EXECUTE privilege)";
        case 1305: return "stored routine does not exist";
        case 1049: return "database does not exist";
        case 1146: return "table does not exist (check schema and table name case)";
        case 1054: return "column does not exist";
        case 2002:
        case 2003: return "could not reach MySQL server";
        case 2005: return "could not resolve MySQL hostname";
        default: return "MySQL operation failed";
    }
}

std::string environment(const char* name, const char* fallback = "")
{
    const char* value = std::getenv(name);
    return value ? value : fallback;
}

std::string required_environment(const char* name)
{
    auto value = environment(name);
    if (value.empty()) {
        throw std::runtime_error(std::string("Missing environment variable ") + name);
    }
    return value;
}

unsigned short positive_setting(const char* name, const char* fallback, unsigned short maximum)
{
    const auto value = environment(name, fallback);
    unsigned short number = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, number);
    if (result.ec != std::errc{} || result.ptr != end || number == 0 || number > maximum) {
        throw std::runtime_error(std::string(name) + " must be between 1 and " +
                                 std::to_string(maximum));
    }
    return number;
}

class Database {
public:
    Database()
        : options_{
              {"hostName", sql::SQLString(environment("DARA_DB_URI", "tcp://127.0.0.1:3306"))},
              {"userName", sql::SQLString(required_environment("DARA_DB_USER"))},
              {"password", sql::SQLString(required_environment("DARA_DB_PASSWORD"))},
              {"schema", sql::SQLString(schema_)},
              {"OPT_CHARSET_NAME", sql::SQLString("utf8mb4")},
              {"OPT_CONNECT_TIMEOUT", 3},
              {"OPT_READ_TIMEOUT", 3},
              {"OPT_WRITE_TIMEOUT", 3},
              {"OPT_RECONNECT", false},
          },
          driver_(*sql::mysql::get_mysql_driver_instance())
    {
    }

    bool ready() const
    {
        return query("readiness", "SELECT 1", [](sql::ResultSet& result) {
            return result.next() && result.getInt(1) == 1;
        });
    }

    bool open_quests(const std::string& character_name, std::string& body) const
    {
        return run_statement("sp_QuestGetOpen", [&](sql::Statement& statement) {
            body = quest::get_open(statement, character_name);
            return true;
        });
    }

    bool player(const quest_x::player::Request& request, quest_x::Response& response,
                std::string_view cursor_key) const
    {
        return run_statement("QuestXPlayer", [&](sql::Statement& statement) {
            response = quest_x::player::execute(statement, request, cursor_key);
            return true;
        });
    }

    bool acquisition(const dara_admin::Acquisition& request, quest_x::Response& response) const
    {
        return run_statement("DaraAdmin acquisition", [&](sql::Statement& statement) {
            response = dara_admin::acquisition(statement, request);
            return true;
        }, &response, nullptr, std::nullopt, dara_admin::acquisitionError);
    }

    bool inventory(const std::atomic_bool& cancelled, std::string& body) const
    {
        if (cancelled || !beast::iequals(schema_, "dara")) return false;
        return run_statement("sp_DaraAdminGetInventoryClass", [&](sql::Statement& statement) {
            body = dara_admin::inventory(statement, cancelled);
            return !cancelled;
        });
    }

    bool admin(const quest_x::Query& query, quest_x::Response& response) const
    {
        try {
            return run_statement("QuestXAdmin", [&](sql::Statement& statement) {
                response = quest_x::execute(statement, query, actor_);
                return true;
            }, &response);
        } catch (quest_x::ValidationFailure& failure) {
            response = std::move(failure.response);
            return true;
        } catch (const quest_x::VersionConflict&) {
            // The failed CALL discarded its connection. Read current metadata without retrying the save.
            const auto& save = std::get<quest_x::SaveQuest>(query);
            response = quest_x::conflictResponse(save.expectedVersion, nullptr);
            run_statement("QuestXAdmin conflict", [&](sql::Statement& statement) {
                response = quest_x::readConflict(statement, save);
                return true;
            });
            return true;
        }
    }

    template<quest_x::LootOperation operation>
    bool loot_system(std::chrono::steady_clock::time_point deadline, quest_x::Response& response) const
    {
        constexpr bool refresh = operation == quest_x::LootOperation::refresh;
        // A distinct run_statement specialization keeps each read timeout on
        // its own worker connection, including when alternating with gameplay.
        return run_statement(refresh ? "loot refresh" : "loot status", [&](sql::Statement& statement) {
            if (std::chrono::steady_clock::now() >= deadline) {
                response = quest_x::lootSystemFailure(operation, 504);
                return false;
            }
            response = quest_x::executeLootSystem(statement, operation);
            return true;
        }, &response, nullptr, operation);
    }

    bool sync_mobs(const std::string& body, unsigned limit, mob::Result& result) const
    {
        return run_statement("mob catalog", [&](sql::Statement& statement) {
            mob::synchronize(statement, body, limit, result);
            return true;
        }, nullptr, &result);
    }

    bool check_mob_grants(std::string& body) const
    {
        return run_statement("mob grants", [&](sql::Statement& statement) {
            std::ostringstream json;
            json << R"({"configuredDatabase":)";
            json_string(json, required_environment("DARA_DB_NAME"));
            {
                std::unique_ptr<sql::ResultSet> identity(statement.executeQuery(
                    "SELECT DATABASE() AS selectedDatabase, USER() AS loginIdentity, "
                    "CURRENT_USER() AS effectiveAccount, CURRENT_ROLE() AS activeRoles"));
                json << R"(,"session":)";
                if (write_rows(json, *identity) != 1) return false;
            }
            std::unique_ptr<sql::ResultSet> grants(statement.executeQuery("SHOW GRANTS"));
            json << R"(,"grants":[)";
            bool first = true;
            while (grants->next()) {
                if (!first) json << ',';
                json << "\n  ";
                json_string(json, grants->getString(1).asStdString());
                first = false;
            }
            json << "\n]}";
            body = json.str();
            return true;
        });
    }

    bool latest_loot(std::string& body) const
    {
        return query("latest loot",
                     "SELECT * FROM `Lootinfo` ORDER BY `Storetime` DESC LIMIT 10",
                     [&body](sql::ResultSet& result) {
            std::ostringstream json;
            json << R"({"rows":)";
            const auto rows = write_rows(json, result);
            json << '}';
            body = json.str();
            log(false, "Latest loot returned ", rows, " row(s)");
            return true;
        });
    }

    bool harvest_leaders(std::string& body) const
    {
        return run_statement("sp_GetHarvestLeaders", [&body](sql::Statement& statement) {
            std::ostringstream json;
            json << R"({"resultSets":[)";
            auto has_rows = statement.execute("CALL sp_GetHarvestLeaders()");
            unsigned sets = 0;
            while (has_rows || statement.getUpdateCount() != static_cast<uint64_t>(-1)) {
                if (has_rows) {
                    if (sets++ > 0) {
                        json << ',';
                    }
                    std::unique_ptr<sql::ResultSet> result(statement.getResultSet());
                    const auto rows = write_rows(json, *result);
                    log(false, "sp_GetHarvestLeaders result set ", sets, " returned ", rows, " row(s)");
                }
                has_rows = statement.getMoreResults();
            }
            json << "]}";
            body = json.str();
            return true;
        });
    }

private:
    template <typename Consumer>
    bool query(const char* operation, const char* statement_text, Consumer consume) const
    {
        return run_statement(operation, [&](sql::Statement& statement) {
            std::unique_ptr<sql::ResultSet> result(statement.executeQuery(statement_text));
            return consume(*result);
        });
    }

    struct WorkerConnection {
        explicit WorkerConnection(sql::mysql::MySQL_Driver& driver) : driver(driver)
        {
            driver.threadInit();
        }

        ~WorkerConnection()
        {
            connection.reset();
            driver.threadEnd();
        }

        sql::mysql::MySQL_Driver& driver;
        std::unique_ptr<sql::Connection> connection;
    };

    template <typename Run>
    bool run_statement(const char* operation, Run run, quest_x::Response* admin_response = nullptr,
                       mob::Result* mobs = nullptr,
                       std::optional<quest_x::LootOperation> loot = std::nullopt,
                       decltype(&quest_x::databaseError) map_error = quest_x::databaseError) const
    {
        const auto started = std::chrono::steady_clock::now();
        const auto elapsed = [started] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count();
        };
        const char* phase = "connection";
        try {
            // Each process has one Database configuration. A connection stays on its owning thread.
            thread_local WorkerConnection worker(driver_);
            if (!worker.connection) {
                log(false, "MySQL ", operation, " connecting");
                auto options = options_;
                if (loot) options["OPT_READ_TIMEOUT"] =
                    *loot == quest_x::LootOperation::refresh ? 30 : 15;
                worker.connection.reset(driver_.connect(options));
                log(false, "MySQL ", operation, " connected in ", elapsed(), " ms");
            }
            phase = "query";
            bool success;
            try {
                std::unique_ptr<sql::Statement> statement(worker.connection->createStatement());
                success = run(*statement);
            } catch (...) {
                // A failed statement may leave unread results or a broken connection.
                worker.connection.reset();
                throw;
            }
            log(!success, "MySQL ", operation,
                success ? " completed in " : " returned an unexpected result after ",
                elapsed(), " ms total");
            return success;
        } catch (const mob::CatalogError& error) {
            // CatalogError contains only controlled diagnostics and sanitized labels.
            log(true, "MySQL mob catalog: ", error.what());
            return false;
        } catch (const sql::SQLException& error) {
            if (mobs) mobs->response = mob::databaseError(error);
            if (admin_response) {
                *admin_response = loot && phase == std::string_view("query")
                    ? quest_x::lootSystemError(*loot, error) : map_error(error);
            }
            log(true, "MySQL ", operation, ' ', phase, " failed after ", elapsed(),
                " ms (code ", error.getErrorCode(), ", SQLSTATE ", error.getSQLState(),
                "): ", mysql_error_description(error.getErrorCode()));
            return false;
        }
    }

    const std::string actor_ = environment("DARA_QUEST_ADMIN_ACTOR", "DaraApi");
    const std::string schema_ = required_environment("DARA_DB_NAME");
    const sql::ConnectOptionsMap options_;
    sql::mysql::MySQL_Driver& driver_;
};

enum class Readiness { available, unavailable, busy };

class DatabaseWorkers {
public:
    DatabaseWorkers(net::io_context& context, const Database& database,
                    unsigned workers, unsigned queue_limit)
        : context_(context), database_(database), capacity_(workers + queue_limit), pool_(workers)
    {
    }

    ~DatabaseWorkers()
    {
        pool_.stop();
        pool_.join();
    }

    // Submissions and completions run on the HTTP event loop.
    template <typename Result = std::string, typename Work, typename Completion>
    bool submit(Work work, Completion complete)
    {
        if (pending_ >= capacity_) {
            return false;
        }
        ++pending_;
        net::post(pool_, [this, work = std::move(work), complete = std::move(complete)]() mutable {
            Result body{};
            bool success = false;
            try {
                success = work(database_, body);
            } catch (const std::exception&) {
                log(true, "MySQL worker failed unexpectedly");
            }
            net::post(context_, [this, complete = std::move(complete), success, body = std::move(body)]() mutable {
                --pending_;
                complete(success, std::move(body));
            });
        });
        return true;
    }

private:
    net::io_context& context_;
    const Database& database_;
    const unsigned capacity_;
    unsigned pending_ = 0;
    net::thread_pool pool_;
};

using Request = http::request<http::string_body>;

beast::string_view request_path(const Request& request)
{
    const auto target = request.target();
    return target.substr(0, target.find('?'));
}

bool readable_request(const Request& request)
{
    return request.method() == http::verb::get || request.method() == http::verb::head;
}

Response json_response(const Request& request, beast::string_view route, http::status status,
                       std::string_view body, const char* allow = nullptr)
{
    const auto method = request.method() == http::verb::unknown ? "UNKNOWN" :
                        http::to_string(request.method());
    log(static_cast<unsigned>(status) >= 500, "HTTP ", method, ' ', route,
        " returned ", static_cast<unsigned>(status));

    Response response{status, request.version()};
    response.set(http::field::content_type, "application/json");
    if (allow) {
        response.set(http::field::allow, allow);
    }
    response.keep_alive(false);
    response.content_length(body.size());
    if (request.method() != http::verb::head) {
        response.body() = body;
    }
    return response;
}

Response handle_request(const Request& request, Readiness readiness)
{
    const auto path = request_path(request);
    auto status = http::status::ok;
    std::string_view body = R"({"status":"ok"})";
    if (path != "/health" && path != "/ready") {
        status = http::status::not_found;
        body = R"({"error":"not_found"})";
    } else if (!readable_request(request)) {
        status = http::status::method_not_allowed;
        body = R"({"error":"method_not_allowed"})";
    } else if (path == "/ready" && readiness != Readiness::available) {
        status = http::status::service_unavailable;
        body = readiness == Readiness::busy ? R"({"status":"database_busy"})" :
                                             R"({"status":"database_unavailable"})";
    }

    const auto route = path == "/health" ? "/health" : path == "/ready" ? "/ready" :
                       "<unknown route>";
    return json_response(request, route, status, body,
                         status == http::status::method_not_allowed ? "GET, HEAD" : nullptr);
}

constexpr auto mob_path = "/api/QuestXAdmin/AdminSyncMobCatalog";
constexpr unsigned default_body_limit = 1024 * 1024;
struct MobLimits {
    unsigned bytes = positive_setting("DARA_MOB_MAX_MIB", "10", 64) * default_body_limit;
    unsigned rows = positive_setting("DARA_MOB_MAX_ROWS", "10000", 65535);
};

struct HttpServices {
    auth::Verifier user;
    auth::Verifier quest_admin;
    auth::Verifier dara;
    std::string customer_guid;
    auth::ServerVerifier server;
    std::string cursor_key;
    std::unique_ptr<DatabaseWorkers> player_workers;
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket socket, DatabaseWorkers& database, const HttpServices& services, MobLimits limits)
        : stream_(std::move(socket)), database_(database), services_(services), limits_(limits)
    {
        parser_.header_limit(8192);
        parser_.body_limit(limits_.bytes);
    }

    void run()
    {
        stream_.expires_after(std::chrono::seconds(5));
        http::async_read_header(stream_, buffer_, parser_,
            [self = shared_from_this()](beast::error_code error, std::size_t) {
                if (!error) {
                    self->respond();
                } else if (error == http::error::body_limit &&
                           request_path(self->parser_.get()).starts_with("/api/QuestXPlayer/")) {
                    self->player_too_large();
                } else if (error == http::error::body_limit && request_path(self->parser_.get()) == mob_path) {
                    if (self->authorize(true)) self->mob_too_large();
                } else if (error == http::error::body_limit && self->acquisition_write()) {
                    self->read_dara();
                } else if (error == http::error::body_limit && self->admin_write_path()) {
                    self->admin_too_large();
                } else if (error == http::error::body_limit &&
                           request_path(self->parser_.get()) == "/QuestGetOpen") {
                    self->write_quest(http::status::payload_too_large, R"({"error":"payload_too_large"})");
                } else if (error != http::error::end_of_stream) {
                    log(true, "HTTP request read failed: ", error.message());
                }
            });
    }

private:
    void deny(bool admin, bool forbidden)
    {
        const auto status = forbidden ? http::status::forbidden : http::status::unauthorized;
        const auto body = admin ? quest_x::error(static_cast<int>(status),
            forbidden ? "FORBIDDEN" : "UNAUTHORIZED",
            forbidden ? "Quest administrator access required." : "A valid bearer token is required.").body
            : std::string(forbidden ? R"({"error":"forbidden"})" : R"({"error":"unauthorized"})");
        const auto& request = parser_.get();
        if (request_path(request) == mob_path) {
            write_mobs({{static_cast<unsigned>(status), body}});
            return;
        }
        auto response = json_response(request, admin ? "/api/QuestXAdmin/" : request_path(request),
                                      status, body);
        if (!forbidden) response.set(http::field::www_authenticate, "Bearer");
        response.set(http::field::cache_control, "no-store");
        write(std::move(response));
    }

    bool authorize(bool admin)
    {
        const auto& request = parser_.get();
        const auto header = request[http::field::authorization];
        if (request.count(http::field::authorization) == 1 &&
            beast::iequals(header.substr(0, 7), "Bearer ")) {
            const auto& verifier = admin ? services_.quest_admin : services_.user;
            identity_ = verifier(std::string(header.substr(7))).identity;
        }
        if (identity_ && (!admin || identity_->quest_admin)) return true;
        deny(admin, identity_.has_value());
        return false;
    }

    void respond()
    {
        const auto& request = parser_.get();
        const auto path = request_path(request);
        if (path == dara_admin::inventory_path || path == dara_admin::acquisition_path || acquisition_write())
            return read_dara();
        if (path.starts_with("/api/QuestXPlayer/")) {
            read_player(path);
            return;
        }
        if (path == mob_path) {
            if (authorize(true)) read_mobs();
            return;
        }
        parser_.body_limit(default_body_limit);
        if (parser_.content_length().value_or(0) > default_body_limit) {
            if (admin_write_path()) admin_too_large();
            else if (path == "/QuestGetOpen")
                write_quest(http::status::payload_too_large, R"({"error":"payload_too_large"})");
            return;
        }
        const bool is_admin = path.starts_with("/api/QuestXAdmin/");
        if ((is_admin || path == "/QuestGetOpen") && !authorize(is_admin)) return;

        // The loopback listener also receives Apache requests marked by the HTTPS vhost.
        if (path == "/ready" && (request.count("X-Forwarded-Proto") ||
                request.count("X-Forwarded-For") || request.count("Forwarded"))) {
            deny(false, true);
            return;
        }
        if (admin_write_path()) return read_admin_write();
        auto target = request.target();
        auto admin = quest_x::route({target.data(), target.size()}, request.method() == http::verb::get);
        if (!std::holds_alternative<std::monostate>(admin)) {
            submit_admin(std::move(admin));
            return;
        }
        if (request_path(request) == "/QuestGetOpen") {
            if (parser_.content_length().value_or(0) > 16384) {
                write_quest(http::status::payload_too_large, R"({"error":"payload_too_large"})");
                return;
            }
            parser_.body_limit(16384);
            if (request.method() != http::verb::post) {
                write_quest(http::status::method_not_allowed, R"({"error":"method_not_allowed"})", "POST");
                return;
            }
            read_quest_body();
            return;
        }
        if (request_path(request) == "/ready" && readable_request(request)) {
            if (!database_.submit(
                    [](const Database& database, std::string&) { return database.ready(); },
                    [self = shared_from_this()](bool success, std::string) {
                        self->write_response(success ? Readiness::available : Readiness::unavailable);
                    })) {
                write_response(Readiness::busy);
            }
            return;
        }
        write_response(Readiness::available);
    }

    void read_admin_write()
    {
        const auto& request = parser_.get();
        const auto path = request_path(request);
        if (request.method() != http::verb::post) {
            write_admin(quest_x::error(405, "METHOD_NOT_ALLOWED", "Use POST for this endpoint."));
        } else if (path == quest_x::refreshPath &&
                   (request.count("X-Forwarded-Proto") != 1 ||
                    !beast::iequals(request["X-Forwarded-Proto"], "https"))) {
            write_admin(quest_x::error(403, "HTTPS_REQUIRED", "Use HTTPS."));
        } else if (!beast::iequals(request[http::field::content_type].substr(
                       0, request[http::field::content_type].find(';')), "application/json")) {
            write_admin(quest_x::error(415, "UNSUPPORTED_MEDIA_TYPE", "Use application/json."));
        } else if (request.target().find('?') != beast::string_view::npos) {
            write_admin(quest_x::error(400, "INVALID_QUERY_PARAMETERS", "Use the JSON request body."));
        } else if (parser_.is_done()) {
            parse_admin_body();
        } else {
            stream_.expires_after(std::chrono::seconds(5));
            http::async_read(stream_, buffer_, parser_,
                [self = shared_from_this()](beast::error_code error, std::size_t) {
                    if (!error) self->parse_admin_body();
                    else if (error == http::error::body_limit) self->admin_too_large();
                    else self->write_admin(quest_x::error(400, "INVALID_REQUEST", "Invalid request body."));
                });
        }
    }

    bool acquisition_write() const
    {
        const auto path = request_path(parser_.get());
        return path == dara_admin::update_path || path == dara_admin::reset_path;
    }

    void submit_acquisition(dara_admin::Parsed parsed)
    {
        if (auto* error = std::get_if<quest_x::Response>(&parsed)) return write_admin(*error);
        if (!database_.submit<quest_x::Response>(
                [query = std::get<dara_admin::Acquisition>(std::move(parsed))]
                (const Database& database, quest_x::Response& response) {
                    return database.acquisition(query, response);
                },
                [self = shared_from_this()](bool, quest_x::Response response) {
                    if (!response.status) response = quest_x::error(500, "DATABASE_ERROR",
                        "Could not confirm the item acquisition policy.");
                    self->write_admin(response);
                })) write_admin(quest_x::error(503, "DATABASE_BUSY", "Database busy."));
    }

    void reject_dara(const char* reason, unsigned status = 401)
    {
        const auto path = request_path(parser_.get());
        log(false, "DaraAdmin ", path.substr(path.rfind('/') + 1), " rejected status=", status, " reason=", reason);
        if (std::string_view(reason) == "HTTPS_REQUIRED")
            return write_admin(quest_x::error(403, "HTTPS_REQUIRED", "Use HTTPS."));
        if (status == 401)
            return write_admin(quest_x::error(401, "UNAUTHORIZED", "A valid bearer token is required."));
        write_admin(quest_x::error(403, "FORBIDDEN", "Dara administrator access required."));
    }

    void read_dara()
    {
        const auto& request = parser_.get();
        const auto count = request.count(http::field::authorization);
        if (!count) return reject_dara("AUTH_HEADER_MISSING");
        if (count != 1) return reject_dara("AUTH_HEADER_DUPLICATE");
        const auto header = request[http::field::authorization];
        if (!beast::iequals(header.substr(0, 7), "Bearer ") || header.size() <= 7)
            return reject_dara("AUTH_HEADER_INVALID");

        auto verified = services_.dara(std::string(header.substr(7)));
        if (!verified.identity) return reject_dara(verified.rejection);
        identity_ = std::move(verified.identity);
        if (!identity_->dara_admin) return reject_dara("DARA_ADMIN_ROLE_MISSING", 403);
        if (!services_.customer_guid.empty()) {
            if (!request.count("X-CustomerGUID")) return reject_dara("CUSTOMER_GUID_MISSING", 403);
            if (request.count("X-CustomerGUID") != 1 || request["X-CustomerGUID"] != services_.customer_guid)
                return reject_dara("CUSTOMER_GUID_INVALID", 403);
        }
        if (request.count("X-Forwarded-Proto") != 1 || !beast::iequals(request["X-Forwarded-Proto"], "https")) {
            return reject_dara("HTTPS_REQUIRED", 403);
        }
        if (acquisition_write()) {
            parser_.body_limit(default_body_limit);
            if (parser_.content_length().value_or(0) > default_body_limit) return admin_too_large();
            return read_admin_write();
        }
        if (request.method() != http::verb::get)
            return write_admin(quest_x::error(405, "METHOD_NOT_ALLOWED", "Use GET for this endpoint."));
        if (request_path(request) == dara_admin::acquisition_path) {
            if (!parser_.is_done())
                return write_admin(quest_x::error(400, "INVALID_ACQUISITION_REQUEST", "No request body expected."));
            return submit_acquisition(dara_admin::parseGet({request.target().data(), request.target().size()}));
        }
        if (request.target() != dara_admin::inventory_path || !parser_.is_done())
            return write_admin(quest_x::error(400, "INVALID_REQUEST", "No parameters or body expected."));

        auto cancelled = std::make_shared<std::atomic_bool>(false);
        if (!database_.submit(
                [cancelled](const Database& database, std::string& body) {
                    return database.inventory(*cancelled, body);
                },
                [self = shared_from_this(), cancelled](bool ok, std::string body) {
                    beast::error_code ignored;
                    self->stream_.socket().cancel(ignored);
                    if (*cancelled) return;
                    if (ok) self->write_admin({200, std::move(body)});
                    else self->write_admin(quest_x::error(500, "DATABASE_ERROR", "Could not read inventory."));
                })) {
            return write_admin(quest_x::error(503, "DATABASE_BUSY", "Database busy."));
        }
        // A disconnected proxy can cancel queued work and row processing.
        stream_.socket().async_wait(tcp::socket::wait_read,
            [self = shared_from_this(), cancelled](beast::error_code ec) {
                if (ec == net::error::operation_aborted) return;
                beast::error_code error;
                if (ec || self->stream_.socket().available(error) == 0) *cancelled = true;
            });
    }

    void write_mobs(mob::Result result)
    {
        auto& reply = result.response;
        if (!reply.status) reply = quest_x::error(500, "IMPORT_FAILED", "Could not confirm the catalog import.");
        std::ostringstream actor;
        json_string(actor, identity_ ? identity_->character : "");
        log(reply.status >= 500, "Mob catalog actor=", actor.str(), " status=", reply.status,
            " count=", result.count, " batch=", result.batch, " duration_ms=",
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started_).count());
        auto response = json_response(parser_.get(), mob_path, static_cast<http::status>(reply.status),
                                      reply.body, reply.status == 405 ? "POST" : nullptr);
        if (reply.status == 401) response.set(http::field::www_authenticate, "Bearer");
        response.set(http::field::cache_control, "no-store");
        write(std::move(response));
    }

    void mob_too_large()
    {
        write_mobs({quest_x::error(413, "PAYLOAD_TOO_LARGE", "The catalog exceeds the body limit.")});
    }

    void read_mobs()
    {
        const auto& request = parser_.get();
        auto media = request[http::field::content_type];
        auto separator = media.find(';');
        auto charset = separator == media.npos ? beast::string_view{} :
            media.substr(separator + 1);
        while (!charset.empty() && (charset.front() == ' ' || charset.front() == '\t')) charset.remove_prefix(1);
        if (request.count("X-Forwarded-Proto") != 1 ||
                   !beast::iequals(request["X-Forwarded-Proto"], "https")) {
            write_mobs({quest_x::error(403, "HTTPS_REQUIRED", "Use HTTPS.")});
        } else if (request.method() != http::verb::post) {
            write_mobs({quest_x::error(405, "METHOD_NOT_ALLOWED", "Use POST for this endpoint.")});
        } else if (request.target() != mob_path) {
            write_mobs({quest_x::error(400, "INVALID_REQUEST", "Use the JSON request body.")});
        } else if (request.count(http::field::content_type) != 1 ||
                   !beast::iequals(media.substr(0, separator), "application/json") ||
                   (!charset.empty() && !beast::iequals(charset, "charset=utf-8") &&
                    !beast::iequals(charset, "charset=\"utf-8\""))) {
            write_mobs({quest_x::error(415, "UNSUPPORTED_MEDIA_TYPE", "Use UTF-8 application/json.")});
        } else if (parser_.is_done()) {
            submit_mobs();
        } else {
            stream_.expires_after(std::chrono::seconds(30));
            http::async_read(stream_, buffer_, parser_,
                [self = shared_from_this()](beast::error_code ec, std::size_t) {
                    if (!ec) self->submit_mobs();
                    else if (ec == http::error::body_limit) self->mob_too_large();
                    else self->write_mobs({quest_x::error(400, "INVALID_REQUEST", "Invalid request body.")});
                });
        }
    }

    void submit_mobs()
    {
        if (!database_.submit<mob::Result>(
                [body = std::move(parser_.get().body()), limit = limits_.rows]
                (const Database& database, mob::Result& result) {
                    return database.sync_mobs(body, limit, result);
                },
                [self = shared_from_this()](bool, mob::Result result) {
                    self->write_mobs(std::move(result));
                })) {
            write_mobs({quest_x::error(503, "DATABASE_BUSY", "Database busy.")});
        }
    }

    bool admin_write_path() const
    {
        const auto path = request_path(parser_.get());
        return acquisition_write() || quest_x::writePath({path.data(), path.size()});
    }

    void admin_too_large()
    {
        write_admin(quest_x::error(413, "PAYLOAD_TOO_LARGE", "The request exceeds 1 MiB."));
    }

    void parse_admin_body()
    {
        const auto& request = parser_.get();
        auto path = request_path(request);
        if (acquisition_write())
            return submit_acquisition(dara_admin::parseChange(request.body(), identity_->character,
                                                             path == dara_admin::reset_path));
        submit_admin(quest_x::parseWrite({path.data(), path.size()}, request.body(), identity_->character));
    }

    void submit_loot_system(quest_x::LootOperation operation)
    {
        using Operation = quest_x::LootOperation;
        const bool refresh = operation == Operation::refresh;
        // Include queue time and leave room for Unreal's 35s / 20s client timeouts.
        const auto deadline = started_ + std::chrono::seconds(refresh ? 32 : 17);
        auto timer = std::make_shared<net::steady_timer>(stream_.get_executor(), deadline);
        auto self = shared_from_this();
        if (!database_.submit<quest_x::Response>(
                [operation, deadline](const Database& database, quest_x::Response& result) {
                    if (std::chrono::steady_clock::now() >= deadline) {
                        result = quest_x::lootSystemFailure(operation, 504);
                        return false;
                    }
                    return operation == Operation::refresh
                        ? database.loot_system<Operation::refresh>(deadline, result)
                        : database.loot_system<Operation::status>(deadline, result);
                },
                [self, timer, operation](bool, quest_x::Response result) {
                    timer->cancel();
                    if (self->loot_replied_) return;
                    self->loot_replied_ = true;
                    if (!result.status) result = quest_x::lootSystemFailure(operation, 500);
                    self->write_admin(result);
                })) {
            write_admin(quest_x::error(503, "DATABASE_BUSY", "Database busy."));
            return;
        }
        // Both callbacks run on the HTTP event loop. A late CALL may still
        // commit, so never retry it or send a second response.
        timer->async_wait([self, operation](beast::error_code ec) {
            if (ec || self->loot_replied_) return;
            self->loot_replied_ = true;
            self->write_admin(quest_x::lootSystemFailure(operation, 504));
        });
    }

    void submit_admin(quest_x::Route admin)
    {
        if (auto* response = std::get_if<quest_x::Response>(&admin)) {
            write_admin(*response);
            return;
        }
        if (auto* operation = std::get_if<quest_x::LootOperation>(&admin)) {
            submit_loot_system(*operation);
            return;
        }
        if (auto* query = std::get_if<quest_x::Query>(&admin)) {
            if (auto* loot = std::get_if<quest_x::GetMobLootOverview>(query))
                loot_id_ = loot->mobId;
            if (!database_.submit<quest_x::Response>(
                    [query = std::move(*query)](const Database& database, quest_x::Response& result) {
                        return database.admin(query, result);
                    },
                    [self = shared_from_this()](bool, quest_x::Response result) {
                        if (!result.status) result = quest_x::internalError();
                        self->write_admin(result);
                    })) {
                write_admin(quest_x::error(503, "DATABASE_BUSY", "Database busy."));
            }
            return;
        }
    }

    void write_player(const quest_x::Response& result)
    {
        auto response = json_response(parser_.get(), "/api/QuestXPlayer/", static_cast<http::status>(result.status),
                                      result.body, result.status == 405 ? "POST" : nullptr);
        response.set(http::field::cache_control, "no-store");
        if (result.status == 401) response.set(http::field::www_authenticate, "Bearer");
        write(std::move(response));
    }

    void player_too_large()
    {
        write_player(quest_x::error(413, "PAYLOAD_TOO_LARGE", "Request exceeds 64 KiB."));
    }

    void read_player(beast::string_view path)
    {
        const auto& request = parser_.get();
        auto op = quest_x::player::route({path.data(), path.size()});
        if (!op || !services_.server)
            return write_player(quest_x::error(404, "NOT_FOUND", "Unknown operation."));
        auto header = request[http::field::authorization];
        std::optional<std::string> server;
        if (request.count(http::field::authorization) == 1 && beast::iequals(header.substr(0,7), "Bearer "))
            server = services_.server(std::string(header.substr(7)));
        if (!server) return write_player(quest_x::error(401, "UNAUTHORIZED", "Game server token required."));
        if (request.method() != http::verb::post)
            return write_player(quest_x::error(405, "METHOD_NOT_ALLOWED", "Use POST."));
        if (request.target().find('?') != beast::string_view::npos)
            return write_player(quest_x::error(400, "INVALID_QUERY_PARAMETERS", "Use the JSON request body."));
        auto type = request[http::field::content_type];
        if (!beast::iequals(type.substr(0, type.find(';')), "application/json"))
            return write_player(quest_x::error(415, "UNSUPPORTED_MEDIA_TYPE", "Use application/json."));
        if (parser_.content_length().value_or(0) > quest_x::player::bodyLimit) return player_too_large();
        parser_.body_limit(quest_x::player::bodyLimit);
        if (parser_.is_done()) return submit_player(*op, *server);
        stream_.expires_after(std::chrono::seconds(5));
        http::async_read(stream_, buffer_, parser_,
            [self = shared_from_this(), op, server = *server](beast::error_code ec, std::size_t) {
                if (!ec) self->submit_player(*op, server);
                else if (ec == http::error::body_limit) self->player_too_large();
                else self->write_player(quest_x::error(400, "INVALID_REQUEST", "Invalid request body."));
            });
    }

    void submit_player(const quest_x::player::Operation& op, const std::string& server)
    {
        auto parsed = quest_x::player::parse(op, parser_.get().body(), server, services_.cursor_key);
        if (auto* error = std::get_if<quest_x::Response>(&parsed)) return write_player(*error);
        auto query = std::get<quest_x::player::Request>(std::move(parsed));
        const auto submitted = std::chrono::steady_clock::now();
        struct Outcome {
            quest_x::Response response;
            std::chrono::microseconds waited{};
        };
        auto complete = [self = shared_from_this(), op, server, character = query.character, submitted]
                        (bool, Outcome outcome) {
            auto& result = outcome.response;
            if (!result.status) result = op.mutation
                ? quest_x::error(503, "RESULT_UNKNOWN", "Retry the same command ID.")
                : quest_x::error(503, "DATABASE_UNAVAILABLE", "Journal unavailable.");

            const auto elapsed = std::chrono::steady_clock::now() - submitted;
            std::ostringstream name;
            json_string(name, character);
            log(result.status >= 500, "QuestXPlayer queue_us=", outcome.waited.count(),
                " operation=", op.name, " character=", name.str(), " server=", server,
                " status=", result.status, " duration_ms=",
                std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(),
                result.status == 200 && std::string_view(op.name) == "Bootstrap" ? " quests loaded" : "");
            self->write_player(result);
        };
        if (!services_.player_workers->submit<Outcome>(
            [query = std::move(query), submitted, &key = services_.cursor_key]
            (const Database& database, Outcome& outcome) {
                outcome.waited = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - submitted);
                if (outcome.waited >= std::chrono::seconds(3)) {
                    outcome.response = quest_x::error(503, "DATABASE_BUSY", "Queue deadline exceeded.");
                    return false;
                }
                return database.player(query, outcome.response, key);
            }, complete)) {
            complete(false, {quest_x::error(503, "DATABASE_BUSY", "Database busy.")});
        }
    }

    void read_quest_body()
    {
        if (parser_.is_done()) {
            submit_quest();
            return;
        }
        stream_.expires_after(std::chrono::seconds(5));
        http::async_read(stream_, buffer_, parser_,
            [self = shared_from_this()](beast::error_code error, std::size_t) {
                if (!error) {
                    self->submit_quest();
                } else if (error == http::error::body_limit) {
                    self->write_quest(http::status::payload_too_large, R"({"error":"payload_too_large"})");
                } else {
                    log(true, "HTTP quest body read failed: ", error.message());
                    self->write_quest(http::status::bad_request, R"({"error":"invalid_request_body"})");
                }
            });
    }

    void submit_quest()
    {
        auto name = quest::parse_character_name(parser_.get().body());
        if (!name) {
            write_quest(http::status::bad_request, R"({"error":"invalid_char_name"})");
            return;
        }
        if (!identity_ || identity_->character != *name) {
            deny(false, true);
            return;
        }
        if (!database_.submit(
                [name = std::move(*name)](const Database& database, std::string& body) {
                    return database.open_quests(name, body);
                },
                [self = shared_from_this()](bool success, std::string body) {
                    std::ostringstream character;
                    json_string(character, self->identity_->character);
                    log(!success, "QuestGetOpen character=", character.str(), " status=", success ? 200 : 503);
                    if (success) {
                        self->write_quest(http::status::ok, body);
                    } else {
                        self->write_quest(http::status::service_unavailable,
                                          R"({"error":"database_unavailable"})");
                    }
                })) {
            write_quest(http::status::service_unavailable, R"({"error":"database_busy"})");
        }
    }

    void write_admin(const quest_x::Response& result)
    {
        const auto& request = parser_.get();
        const auto path = request_path(request);
        if (path == quest_x::statusPath || path == quest_x::refreshPath ||
            path == quest_x::resetPreviewPath || path == quest_x::resetPath) {
            std::ostringstream actor;
            json_string(actor, identity_ ? identity_->character : "");
            log(result.status >= 500, path == quest_x::refreshPath ? "Loot refresh" :
                path == quest_x::statusPath ? "Loot status" :
                path == quest_x::resetPath ? "Quest reset" : "Quest reset preview",
                " actor=", actor.str(), " status=", result.status, " duration_ms=",
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started_).count());
        }
        if (loot_id_) {
            std::ostringstream audit;
            audit << "Mob loot overview actor=";
            json_string(audit, identity_->character);
            audit << " mobId=";
            json_string(audit, *loot_id_);
            audit << " status=" << result.status;
            if (result.lootLog) {
                audit << " overviewStatus=";
                json_string(audit, result.lootLog->overviewStatus);
                audit << " items=" << result.lootLog->items;
            }
            log(result.status >= 500, audit.str(), " duration_ms=",
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started_).count());
        }
        auto response = json_response(request, request_path(request), static_cast<http::status>(result.status),
                                      result.body, result.status == 405 ? (admin_write_path() ? "POST" : "GET") : nullptr);
        if (result.status == 401) response.set(http::field::www_authenticate, "Bearer");
        response.set(http::field::cache_control, "no-store");
        write(std::move(response));
    }

    void write_quest(http::status status, std::string_view body, const char* allow = nullptr)
    {
        write(json_response(parser_.get(), "/QuestGetOpen", status, body, allow));
    }

    void write_response(Readiness readiness)
    {
        write(handle_request(parser_.get(), readiness));
    }

    void write(Response response)
    {
        response_ = std::move(response);
        stream_.expires_after(std::chrono::seconds(5));
        http::async_write(stream_, response_,
            [self = shared_from_this()](beast::error_code error, std::size_t) {
                if (error) {
                    log(true, "HTTP response write failed: ", error.message());
                }
                beast::error_code ignored;
                self->stream_.socket().shutdown(tcp::socket::shutdown_send, ignored);
            });
    }

    beast::tcp_stream stream_;
    beast::flat_buffer buffer_{8192};
    http::request_parser<http::string_body> parser_;
    Response response_;
    DatabaseWorkers& database_;
    const HttpServices& services_;
    std::optional<auth::Identity> identity_;
    bool loot_replied_ = false;
    std::optional<std::string> loot_id_;
    MobLimits limits_;
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
};

void accept_connections(tcp::acceptor& acceptor, DatabaseWorkers& database, const HttpServices& services, MobLimits limits)
{
    acceptor.async_accept([&acceptor, &database, &services, limits](beast::error_code error, tcp::socket socket) {
        if (!error) {
            std::make_shared<Session>(std::move(socket), database, services, limits)->run();
        } else if (error == net::error::operation_aborted) {
            return;
        } else {
            throw boost::system::system_error(error);
        }
        accept_connections(acceptor, database, services, limits);
    });
}
} // namespace

int main(int argc, char* argv[])
{
    const std::string_view command = argc == 2 ? argv[1] : "";
    if (argc > 2 || (argc == 2 && command != "Test1" && command != "Test2" &&
                                 command != "CheckMobGrants")) {
        log(true, "Usage: DaraApi [Test1|Test2|CheckMobGrants]");
        return EXIT_FAILURE;
    }
    try {
        const Database database;
        if (argc == 2) {
            std::string rows;
            const bool success = command == "Test1" ? database.latest_loot(rows) :
                                 command == "Test2" ? database.harvest_leaders(rows) :
                                 database.check_mob_grants(rows);
            if (!success) {
                return EXIT_FAILURE;
            }
            std::cout << rows << std::endl;
            return std::cout ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        const auto user_key = required_environment("DARA_API_JWT_SECRET");
        const auto server_key = environment("DARA_QUEST_SERVER_JWT_SECRET");
        if (server_key == user_key) throw std::runtime_error("Quest server requires a separate signing key");
        const auto address = net::ip::address_v4::loopback();
        const auto port = positive_setting("DARA_API_PORT", "8080", 65535);
        const auto workers = positive_setting("DARA_DB_WORKERS", "4", 64);
        const auto queue_limit = positive_setting("DARA_DB_QUEUE_LIMIT", "16", 1024);
        net::io_context context{1};
        tcp::acceptor acceptor{context, {address, port}};

        DatabaseWorkers database_workers(context, database, workers, queue_limit);
        HttpServices services{auth::make_verifier(user_key, auth::Policy::quest_open),
                              auth::make_verifier(user_key, auth::Policy::quest_admin),
                              auth::make_verifier(user_key, auth::Policy::dara_admin),
                              environment("DARA_CUSTOMER_GUID"), auth::make_server_verifier(server_key), {}, {}};
        if (services.server) {
            services.cursor_key = quest_x::player::signCursor(server_key, "derive", "quest-player-v1");
            const auto player_workers = positive_setting("DARA_QUEST_PLAYER_WORKERS", "8", 64);
            const auto player_queue = positive_setting("DARA_QUEST_PLAYER_QUEUE_LIMIT", "128", 1024);
            services.player_workers = std::make_unique<DatabaseWorkers>(context, database, player_workers, player_queue);
            log(false, "QuestX Player enabled with ", player_workers, " worker(s) and ", player_queue, " waiting slot(s)");
        }
        net::signal_set signals(context, SIGINT, SIGTERM);
        signals.async_wait([&context](beast::error_code error, int) {
            if (!error) {
                context.stop();
            }
        });

        log(false, "DaraApi listening on ", acceptor.local_endpoint(), " with ", workers,
            " database worker(s) and ", queue_limit, " waiting slot(s)");
        accept_connections(acceptor, database_workers, services, MobLimits{});
        context.run();
    } catch (const std::exception& error) {
        log(true, "DaraApi: ", error.what());
        return EXIT_FAILURE;
    }
}
