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
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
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

template <typename... Parts>
void log(bool error, const Parts&... parts)
{
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&time, &utc);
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

unsigned short listen_port()
{
    const auto value = environment("DARA_API_PORT", "8080");
    unsigned short port = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end || port == 0) {
        throw std::runtime_error("DARA_API_PORT must be between 1 and 65535");
    }
    return port;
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
          }
    {
    }

    bool ready() const
    {
        return query("readiness", "SELECT 1", [](sql::ResultSet& result) {
            return result.next() && result.getInt(1) == 1;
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

    template <typename Run>
    bool run_statement(const char* operation, Run run) const
    {
        const auto started = std::chrono::steady_clock::now();
        const auto elapsed = [started] {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - started).count();
        };
        const char* phase = "connection";
        try {
            log(false, "MySQL ", operation, " connecting");
            auto* driver = sql::mysql::get_mysql_driver_instance();
            auto options = options_;
            std::unique_ptr<sql::Connection> connection(driver->connect(options));
            log(false, "MySQL ", operation, " connected in ", elapsed(), " ms");
            phase = "query";
            std::unique_ptr<sql::Statement> statement(connection->createStatement());
            const bool success = run(*statement);
            log(!success, "MySQL ", operation,
                success ? " completed in " : " returned an unexpected result after ",
                elapsed(), " ms total");
            return success;
        } catch (const sql::SQLException& error) {
            log(true, "MySQL ", operation, ' ', phase, " failed after ", elapsed(),
                " ms (code ", error.getErrorCode(), ", SQLSTATE ", error.getSQLState(),
                "): ", mysql_error_description(error.getErrorCode()));
            return false;
        }
    }

    sql::ConnectOptionsMap options_;
};

Response handle_request(const http::request<http::empty_body>& request, const Database& database)
{
    auto path = request.target();
    path = path.substr(0, path.find('?'));

    auto status = http::status::ok;
    std::string_view body = R"({"status":"ok"})";
    if (path != "/health" && path != "/ready") {
        status = http::status::not_found;
        body = R"({"error":"not_found"})";
    } else if (request.method() != http::verb::get && request.method() != http::verb::head) {
        status = http::status::method_not_allowed;
        body = R"({"error":"method_not_allowed"})";
    } else if (path == "/ready" && !database.ready()) {
        status = http::status::service_unavailable;
        body = R"({"status":"database_unavailable"})";
    }

    const auto route = path == "/health" ? "/health" : path == "/ready" ? "/ready" :
                       "<unknown route>";
    const auto method = request.method() == http::verb::unknown ? "UNKNOWN" :
                        http::to_string(request.method());
    log(static_cast<unsigned>(status) >= 500, "HTTP ", method, ' ', route,
        " returned ", static_cast<unsigned>(status));

    Response response{status, request.version()};
    response.set(http::field::content_type, "application/json");
    if (status == http::status::method_not_allowed) {
        response.set(http::field::allow, "GET, HEAD");
    }
    response.keep_alive(false);
    response.content_length(body.size());
    if (request.method() != http::verb::head) {
        response.body() = body;
    }
    return response;
}

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket socket, const Database& database)
        : stream_(std::move(socket)), database_(database)
    {
        parser_.header_limit(8192);
    }

    void run()
    {
        stream_.expires_after(std::chrono::seconds(5));
        http::async_read_header(stream_, buffer_, parser_,
            [self = shared_from_this()](beast::error_code error, std::size_t) {
                if (!error) {
                    self->respond();
                } else if (error != http::error::end_of_stream) {
                    log(true, "HTTP request read failed: ", error.message());
                }
            });
    }

private:
    void respond()
    {
        response_ = handle_request(parser_.get(), database_);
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
    http::request_parser<http::empty_body> parser_;
    Response response_;
    const Database& database_;
};

void accept_connections(tcp::acceptor& acceptor, const Database& database)
{
    acceptor.async_accept([&acceptor, &database](beast::error_code error, tcp::socket socket) {
        if (!error) {
            std::make_shared<Session>(std::move(socket), database)->run();
        } else if (error == net::error::operation_aborted) {
            return;
        } else {
            throw boost::system::system_error(error);
        }
        accept_connections(acceptor, database);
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

        const auto address = net::ip::make_address(environment("DARA_API_HOST", "127.0.0.1"));
        const auto port = listen_port();
        net::io_context context{1};
        tcp::acceptor acceptor{context, {address, port}};

        log(false, "DaraApi listening on ", acceptor.local_endpoint());
        accept_connections(acceptor, database);
        context.run();
    } catch (const std::exception& error) {
        log(true, "DaraApi: ", error.what());
        return EXIT_FAILURE;
    }
}
