//
// Created by yuzhang on 2026/10/5.
//

#pragma once
#include <string>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <jwt-cpp/jwt.h>
#include <jwt-cpp/traits/open-source-parsers-jsoncpp/traits.h>

namespace util
{
    class JwtUtil
    {
    public:
        using JwtTraits = jwt::traits::open_source_parsers_jsoncpp;

        static constexpr int64_t k_expiration_time_mills = 2592000000L;

        static std::string required_secret(const char* name)
        {
            const char* value = std::getenv(name);
            if (value == nullptr || *value == '\0')
            {
                throw std::runtime_error(std::string("missing required environment variable: ") + name);
            }
            return value;
        }

        std::string create(int64_t user_id, std::chrono::system_clock::time_point expire_at) const
        {
            return jwt::create<JwtTraits>()
            .set_subject(std::to_string(user_id))
            .set_issued_at(std::chrono::system_clock::now())
            .set_expires_at(expire_at)
            .sign(jwt::algorithm::hs512{required_secret("JWT_SECRET")});
        }

        std::string create_read_only(int64_t user_id,
                                     std::chrono::system_clock::time_point expire_at,
                                     const std::string& audience) const
        {
            if (audience.empty())
            {
                throw std::runtime_error("missing read-only token audience");
            }
            Json::Value audience_claim(Json::arrayValue);
            audience_claim.append(audience);
            return jwt::create<JwtTraits>()
                .set_subject(std::to_string(user_id))
                .set_issuer("stock-lab-backend")
                .set_audience(JwtTraits::array_type(audience_claim))
                .set_payload_claim("scope", JwtTraits::value_type("portfolio:read"))
                .set_payload_claim("read_only", JwtTraits::value_type(true))
                .set_issued_at(std::chrono::system_clock::now())
                .set_expires_at(expire_at)
                .sign(jwt::algorithm::hs512{required_secret("STOCK_LAB_AI_JWT_SECRET")});
        }

        std::string create_ai_token(int64_t user_id,
                                    std::chrono::system_clock::time_point expire_at,
                                    const std::string& audience) const
        {
            if (audience.empty())
            {
                throw std::runtime_error("missing AI token audience");
            }
            Json::Value audience_claim(Json::arrayValue);
            audience_claim.append(audience);
            return jwt::create<JwtTraits>()
                .set_subject(std::to_string(user_id))
                .set_issuer("stock-lab-backend")
                .set_audience(JwtTraits::array_type(audience_claim))
                .set_payload_claim("scope", JwtTraits::value_type("portfolio:read portfolio:write"))
                .set_payload_claim("read_only", JwtTraits::value_type(false))
                .set_issued_at(std::chrono::system_clock::now())
                .set_expires_at(expire_at)
                .sign(jwt::algorithm::hs512{required_secret("STOCK_LAB_AI_JWT_SECRET")});
        }

        std::string resolve_ai_user_id(const std::string& token, const std::string& audience) const
        {
            auto decoded = jwt::decode<JwtTraits>(token);
            jwt::verify<JwtTraits>()
                .allow_algorithm(jwt::algorithm::hs512{required_secret("STOCK_LAB_AI_JWT_SECRET")})
                .with_issuer("stock-lab-backend")
                .with_audience(audience)
                .verify(decoded);
            if (decoded.get_payload_claim("read_only").as_boolean() ||
                decoded.get_payload_claim("scope").as_string() != "portfolio:read portfolio:write")
            {
                throw std::runtime_error("invalid AI token scope");
            }
            return decoded.get_subject();
        }

        std::string resolve_user_id(const std::string& token) const
        {
            auto decoded = jwt::decode<JwtTraits>(token);
            jwt::verify<JwtTraits>()
            .allow_algorithm(jwt::algorithm::hs512{required_secret("JWT_SECRET")})
            .verify(decoded);
            return decoded.get_subject();
        }

        std::string resolve_read_only_user_id(const std::string& token,
                                              const std::string& audience) const
        {
            auto decoded = jwt::decode<JwtTraits>(token);
            jwt::verify<JwtTraits>()
                .allow_algorithm(jwt::algorithm::hs512{required_secret("STOCK_LAB_AI_JWT_SECRET")})
                .with_issuer("stock-lab-backend")
                .with_audience(audience)
                .verify(decoded);
            if (!decoded.get_payload_claim("read_only").as_boolean() ||
                decoded.get_payload_claim("scope").as_string() != "portfolio:read")
            {
                throw std::runtime_error("invalid read-only token scope");
            }
            return decoded.get_subject();
        }
    };
}
