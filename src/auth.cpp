#include "auth.h"
#include <string_view>
#include <boost/locale/utf.hpp>
#include <boost/spirit/home/support/char_encoding/unicode/query.hpp>
#include <jwt-cpp/jwt.h>

namespace auth {
namespace {
constexpr int skew = 30;
using JwtVerifier = decltype(jwt::verify());

using Token = decltype(jwt::decode(std::string{}));

// jwt-cpp uses one error for all three time checks. Classify only after rejection.
const char* rejection_reason(const Token& token, std::error_code error)
{
    using Error = jwt::error::token_verification_error;
    if (error == Error::wrong_algorithm) return "JWT_ALGORITHM_INVALID";
    if (error.category() == jwt::error::signature_verification_error_category())
        return "JWT_SIGNATURE_INVALID";
    if (error == Error::token_expired) {
        const auto now = std::chrono::system_clock::now();
        if (token.get_expires_at() <= now) return "JWT_EXPIRED";
        if (token.has_payload_claim("nbf") && token.get_not_before() > now) return "JWT_NOT_YET_VALID";
        return "JWT_IAT_IN_FUTURE";
    }
    if (error == Error::audience_missmatch) return "JWT_AUDIENCE_INVALID";
    if (error == Error::claim_value_missmatch) return "JWT_ISSUER_INVALID";
    if (error == Error::missing_claim || error == Error::claim_type_missmatch) {
        if (!token.has_issuer() || token.get_payload_claim("iss").get_type() != jwt::json::type::string)
            return "JWT_ISSUER_INVALID";
        return "JWT_AUDIENCE_INVALID";
    }
    return "JWT_VERIFICATION_FAILED";
}

std::optional<Token> verified_token(const std::string& encoded, const JwtVerifier& verifier,
                                    const char*& reason)
{
    reason = "JWT_MALFORMED";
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
            reason = std::string_view(key) == "iat" ? "JWT_IAT_INVALID" :
                     std::string_view(key) == "exp" ? "JWT_EXP_INVALID" : "JWT_NBF_INVALID";
            const auto seconds = token.get_payload_claim(key).as_integer();
            if (seconds < 0 || seconds > limit) return std::nullopt;
        }
        reason = "JWT_LIFETIME_INVALID";
        if (token.get_expires_at() <= token.get_issued_at()) return std::nullopt;

        reason = "JWT_ALGORITHM_INVALID";
        (void)token.get_algorithm();
        reason = "JWT_VERIFICATION_FAILED";
        std::error_code error;
        verifier.verify(token, error);
        if (error) {
            reason = rejection_reason(token, error);
            return std::nullopt;
        }

        return token;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool valid_character(const std::string& name)
{
    namespace utf = boost::locale::utf;
    bool visible = false;
    for (auto it = name.begin(); it != name.end();) {
        auto cp = utf::utf_traits<char>::decode(it, name.end());
        if (!cp || cp == utf::illegal || cp == utf::incomplete) return false;
        if (!boost::spirit::ucd::is_white_space(cp)) visible = true;
    }
    return visible;
}

Verification verify(const std::string& encoded, const JwtVerifier& verifier, Policy policy)
{
    const char* reason;
    auto decoded = verified_token(encoded, verifier, reason);
    if (!decoded) return {std::nullopt, reason};
    reason = "JWT_CHARACTER_INVALID";
    try {
        const auto& token = *decoded;
        Identity identity{token.get_payload_claim("characterName").as_string()};
        if (identity.character.empty() || (policy == Policy::dara_admin && !valid_character(identity.character)))
            return {std::nullopt, reason};
        if (policy != Policy::quest_open) {
            if (token.get_expires_at() - token.get_issued_at() > std::chrono::seconds(300))
                return {std::nullopt, "JWT_LIFETIME_INVALID"};
            if (token.get_expires_at() <= std::chrono::system_clock::now())
                return {std::nullopt, "JWT_EXPIRED"};
        }
        reason = "JWT_ROLES_INVALID";
        if (token.has_payload_claim("roles")) {
            const auto roles = token.get_payload_claim("roles").as_array();
            for (const auto& role : roles) {
                if (!role.is<std::string>()) return {std::nullopt, reason};
                const auto& name = role.get<std::string>();
                if (policy == Policy::quest_admin && name == "quest_admin") identity.quest_admin = true;
                if (policy == Policy::dara_admin && name == "dara_admin") identity.dara_admin = true;
            }
        }
        return {std::move(identity), nullptr};
    } catch (const std::exception&) {
        // Decoder errors can contain credentials.
        return {std::nullopt, reason};
    }
}

} // namespace

Verifier make_verifier(const std::string& secret, Policy policy)
{
    if (secret.size() < 32)
        throw std::runtime_error("DARA_API_JWT_SECRET requires at least 32 bytes");
    auto verifier = jwt::verify();
    verifier.allow_algorithm(jwt::algorithm::hs256{secret})
            .with_issuer("dara-game-server")
            .with_audience("dara-api")
            .leeway(policy == Policy::quest_open ? skew : 0);
    // Both admin APIs tolerate issuer clock drift only for iat. Keep exp and nbf strict.
    if (policy != Policy::quest_open) verifier.issued_at_leeway(skew);
    return [policy, verifier = std::move(verifier)](const std::string& encoded) {
        return verify(encoded, verifier, policy);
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
        const char* ignored;
        auto token = verified_token(encoded, verifier, ignored);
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
