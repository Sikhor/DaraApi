#include "auth.h"
#include "quest.h"
#include "quest_x_admin_controller.h"
#include "quest_x_admin_service.h"
#include "quest_x_json.h"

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
              {"schema", sql::SQLString(required_environment("DARA_DB_NAME"))},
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

    bool admin(const quest_x::Query& query, quest_x::Response& response) const
    {
        try {
            return run_statement("QuestXAdmin", [&](sql::Statement& statement) {
                response = quest_x::execute(statement, query, actor_);
                return true;
            }, &response);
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
    bool run_statement(const char* operation, Run run, quest_x::Response* admin_response = nullptr) const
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
        } catch (const sql::SQLException& error) {
            if (admin_response) {
                *admin_response = quest_x::databaseError(error);
            }
            log(true, "MySQL ", operation, ' ', phase, " failed after ", elapsed(),
                " ms (code ", error.getErrorCode(), ", SQLSTATE ", error.getSQLState(),
                "): ", mysql_error_description(error.getErrorCode()));
            return false;
        }
    }

    const std::string actor_ = environment("DARA_QUEST_ADMIN_ACTOR", "DaraApi");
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

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket socket, DatabaseWorkers& database, const auth::Verifier& verifier)
        : stream_(std::move(socket)), database_(database), verifier_(verifier)
    {
        parser_.header_limit(8192);
        parser_.body_limit(1024 * 1024);
    }

    void run()
    {
        stream_.expires_after(std::chrono::seconds(5));
        http::async_read_header(stream_, buffer_, parser_,
            [self = shared_from_this()](beast::error_code error, std::size_t) {
                if (!error) {
                    self->respond();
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
            identity_ = verifier_(std::string(header.substr(7)));
        }
        if (identity_ && (!admin || identity_->quest_admin)) return true;
        deny(admin, identity_.has_value());
        return false;
    }

    void respond()
    {
        const auto& request = parser_.get();
        const auto path = request_path(request);
        const bool is_admin = path.starts_with("/api/QuestXAdmin/");
        if ((is_admin || path == "/QuestGetOpen") && !authorize(is_admin)) return;

        // The loopback listener also receives Apache requests marked by the HTTPS vhost.
        if (path == "/ready" && (request.count("X-Forwarded-Proto") ||
                request.count("X-Forwarded-For") || request.count("Forwarded"))) {
            deny(false, true);
            return;
        }
        if (admin_write_path()) {
            if (request.method() != http::verb::post) {
                write_admin(quest_x::error(405, "METHOD_NOT_ALLOWED", "Use POST for this endpoint."));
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
            return;
        }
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

    bool admin_write_path() const
    {
        const auto path = request_path(parser_.get());
        return quest_x::writePath({path.data(), path.size()});
    }

    void admin_too_large()
    {
        write_admin(quest_x::error(413, "PAYLOAD_TOO_LARGE", "The request exceeds 1 MiB."));
    }

    void parse_admin_body()
    {
        const auto& request = parser_.get();
        auto path = request_path(request);
        submit_admin(quest_x::parseWrite({path.data(), path.size()}, request.body()));
    }

    void submit_admin(quest_x::Route admin)
    {
        if (auto* response = std::get_if<quest_x::Response>(&admin)) {
            write_admin(*response);
            return;
        }
        if (auto* query = std::get_if<quest_x::Query>(&admin)) {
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
        auto response = json_response(request, request_path(request), static_cast<http::status>(result.status),
                                      result.body, result.status == 405 ? (admin_write_path() ? "POST" : "GET") : nullptr);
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
    const auth::Verifier& verifier_;
    std::optional<auth::Identity> identity_;
};

void accept_connections(tcp::acceptor& acceptor, DatabaseWorkers& database, const auth::Verifier& verifier)
{
    acceptor.async_accept([&acceptor, &database, &verifier](beast::error_code error, tcp::socket socket) {
        if (!error) {
            std::make_shared<Session>(std::move(socket), database, verifier)->run();
        } else if (error == net::error::operation_aborted) {
            return;
        } else {
            throw boost::system::system_error(error);
        }
        accept_connections(acceptor, database, verifier);
    });
}
} // namespace

int main(int argc, char* argv[])
{
    const std::string_view command = argc == 2 ? argv[1] : "";
    if (argc > 2 || (argc == 2 && command != "Test1" && command != "Test2")) {
        log(true, "Usage: DaraApi [Test1|Test2]");
        return EXIT_FAILURE;
    }
    try {
        const Database database;
        if (argc == 2) {
            std::string rows;
            const bool success = command == "Test1" ? database.latest_loot(rows) :
                                 database.harvest_leaders(rows);
            if (!success) {
                return EXIT_FAILURE;
            }
            std::cout << rows << std::endl;
            return std::cout ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        const auto verifier = auth::make_verifier(required_environment("DARA_API_JWT_SECRET"));
        const auto address = net::ip::address_v4::loopback();
        const auto port = positive_setting("DARA_API_PORT", "8080", 65535);
        const auto workers = positive_setting("DARA_DB_WORKERS", "4", 64);
        const auto queue_limit = positive_setting("DARA_DB_QUEUE_LIMIT", "16", 1024);
        net::io_context context{1};
        tcp::acceptor acceptor{context, {address, port}};

        DatabaseWorkers database_workers(context, database, workers, queue_limit);
        net::signal_set signals(context, SIGINT, SIGTERM);
        signals.async_wait([&context](beast::error_code error, int) {
            if (!error) {
                context.stop();
            }
        });

        log(false, "DaraApi listening on ", acceptor.local_endpoint(), " with ", workers,
            " database worker(s) and ", queue_limit, " waiting slot(s)");
        accept_connections(acceptor, database_workers, verifier);
        context.run();
    } catch (const std::exception& error) {
        log(true, "DaraApi: ", error.what());
        return EXIT_FAILURE;
    }
}
