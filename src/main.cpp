#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <cppconn/exception.h>
#include <cppconn/resultset.h>
#include <cppconn/statement.h>
#include <mysql_driver.h>

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using Response = http::response<http::string_body>;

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
              {"OPT_CONNECT_TIMEOUT", 3},
              {"OPT_READ_TIMEOUT", 3},
              {"OPT_WRITE_TIMEOUT", 3},
          }
    {
    }

    bool ready() const
    {
        try {
            auto* driver = sql::mysql::get_mysql_driver_instance();
            auto options = options_;
            std::unique_ptr<sql::Connection> connection(driver->connect(options));
            std::unique_ptr<sql::Statement> statement(connection->createStatement());
            std::unique_ptr<sql::ResultSet> result(statement->executeQuery("SELECT 1"));
            return result->next() && result->getInt(1) == 1;
        } catch (const sql::SQLException& error) {
            std::cerr << "MySQL readiness check failed (error " << error.getErrorCode() << ")\n";
            return false;
        }
    }

private:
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
                }
            });
    }

private:
    void respond()
    {
        response_ = handle_request(parser_.get(), database_);
        stream_.expires_after(std::chrono::seconds(5));
        http::async_write(stream_, response_,
            [self = shared_from_this()](beast::error_code, std::size_t) {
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

int main()
{
    try {
        const Database database;
        const auto address = net::ip::make_address(environment("DARA_API_HOST", "127.0.0.1"));
        const auto port = listen_port();
        net::io_context context{1};
        tcp::acceptor acceptor{context, {address, port}};

        std::cout << "DaraApi listening on " << acceptor.local_endpoint() << std::endl;
        accept_connections(acceptor, database);
        context.run();
    } catch (const std::exception& error) {
        std::cerr << "DaraApi: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
