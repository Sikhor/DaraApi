#include "auth.h"
#include <string_view>
#include <jwt-cpp/jwt.h>

namespace auth {
namespace {
constexpr int skew = 30;
using JwtVerifier = decltype(jwt::verify());

std::optional<decltype(jwt::decode(std::string{}))> verified_token(const std::string& encoded, const JwtVerifier& verifier)
{
    if (encoded.empty() || encoded.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.") != std::string::npos)
        return std::nullopt;

    try {
        const auto token = jwt::decode(encoded);
        // Bound NumericDates before jwt-cpp converts them to clock durations.
        const auto limit = std::chrono::duration_cast<std::chrono::seconds>(
            jwt::date::duration::max()).count() - skew;
        for (const char* key : {"iat", "exp", "nbf"}) {
            if (!token.has_payload_claim(key) && std::string_view(key) == "nbf") continue;
            const auto seconds = token.get_payload_claim(key).as_integer();
            if (seconds < 0 || seconds > limit) return std::nullopt;
        }
        if (token.get_expires_at() <= token.get_issued_at()) return std::nullopt;

        std::error_code error;
        verifier.verify(token, error);
        if (error) return std::nullopt;

        return token;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<Identity> verify(const std::string& encoded, const JwtVerifier& verifier)
{
    auto decoded = verified_token(encoded, verifier);
    if (!decoded) return std::nullopt;
    try {
        const auto& token = *decoded;
        Identity identity{token.get_payload_claim("characterName").as_string()};
        if (identity.character.empty()) return std::nullopt;
        if (token.has_payload_claim("roles")) {
            const auto roles = token.get_payload_claim("roles").as_array();
            for (const auto& role : roles) {
                if (!role.is<std::string>()) return std::nullopt;
                if (role.get<std::string>() == "quest_admin") identity.quest_admin = true;
            }
        }
        return identity;
    } catch (const std::exception&) {
        // Decoder errors can contain credentials.
        return std::nullopt;
    }
}
}

Verifier make_verifier(const std::string& secret)
{
    if (secret.size() < 32)
        throw std::runtime_error("DARA_API_JWT_SECRET requires at least 32 bytes");
    auto verifier = jwt::verify();
    verifier.allow_algorithm(jwt::algorithm::hs256{secret})
            .with_issuer("dara-game-server")
            .with_audience("dara-api")
            .leeway(skew);
    return [verifier = std::move(verifier)](const std::string& encoded) {
        return verify(encoded, verifier);
    };
}

ServerVerifier make_server_verifier(const std::string& secret)
{
    if (secret.empty()) return {};
    if (secret.size() < 32)
        throw std::runtime_error("DARA_QUEST_SERVER_JWT_SECRET requires at least 32 bytes");
    auto verifier = jwt::verify();
    verifier.allow_algorithm(jwt::algorithm::hs256{secret})
            .with_issuer("dara-server-auth")
            .with_audience("dara-api-questx-player")
            .leeway(skew);
    return [verifier = std::move(verifier)](const std::string& encoded) -> std::optional<std::string> {
        auto token = verified_token(encoded, verifier);
        if (!token) return std::nullopt;
        try {
            auto id = token->get_subject();
            if (id.empty() || id.size() > 128 ||
                id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-") != std::string::npos ||
                token->get_payload_claim("tokenType").as_string() != "game_server")
                return std::nullopt;
            bool allowed = false;
            const auto roles = token->get_payload_claim("roles").as_array();
            for (const auto& role : roles) {
                if (!role.is<std::string>()) return std::nullopt;
                if (role.get<std::string>() == "quest_game_server") allowed = true;
            }
            if (allowed) return id;
        } catch (const std::exception&) {}
        return std::nullopt;
    };
}
}
