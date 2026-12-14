#include "quest_x_admin_service.h"
#include "quest_x_admin_repository.h"
#include "quest_x_json.h"
#include <cppconn/exception.h>
#include <cppconn/statement.h>
#include <string_view>

namespace quest_x {
Response execute(sql::Statement& statement, const Query& query)
{
    // A worker also serves legacy requests. On failure Database discards the connection.
    statement.executeUpdate("SET @qx_tz=@@session.time_zone");
    statement.executeUpdate("SET SESSION time_zone='+00:00'");
    auto response = std::visit([&](const auto& request) {
        return serialize(read(statement, request));
    }, query);
    statement.executeUpdate("SET SESSION time_zone=@qx_tz");
    statement.executeUpdate("SET @qx_tz=NULL");
    return response;
}

Response internalError()
{
    return error(500, "INTERNAL_ERROR", "Could not complete the request.");
}

Response databaseError(const sql::SQLException& e)
{
    if (e.getSQLState() == "45000") {
        const std::string_view message = e.what();
        if (message == "QUEST_NOT_FOUND")
            return error(404, "QUEST_NOT_FOUND", "The requested quest does not exist.");
        if (message == "INVALID_LIST_PARAMETERS")
            return error(400, "INVALID_LIST_PARAMETERS", "Invalid quest list parameters.");
    }
    switch (e.getErrorCode()) {
    case 2002: case 2003: case 2006: case 2013:
        return error(503, "DATABASE_UNAVAILABLE", "Database unavailable.");
    default:
        return internalError();
    }
}
} // namespace quest_x
