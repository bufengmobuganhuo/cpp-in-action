/**
 *
 *  AuthFilter.cc
 *
 */

#include "AuthFilter.h"

#include "dots/JsonResult.h"
#include "utils/JwtUtils.h"

#include <cstdlib>
#include <string>

namespace filter
{
    void AuthFilter::doFilter(const drogon::HttpRequestPtr& req, drogon::FilterCallback&& fcb, drogon::FilterChainCallback&& fccb)
    {
        if (req->method() == drogon::Options)
        {
            fccb();
            return;
        }

        std::string authorization = req->getHeader("Authorization");
        constexpr  std::string_view prefix = "Bearer ";
        if (authorization.rfind(prefix.data(), 0) != 0)
        {
            auto resp = dto::JsonResult::fail(dto::ResultCode::AuthError);
            resp->setStatusCode(drogon::k401Unauthorized);
            fcb(resp);
            return;
        }
        const std::string token = authorization.substr(prefix.size());

        util::JwtUtil jwt_util;
        std::string user_id;
        bool read_only = false;
        bool ai_token = false;
        try
        {
            user_id = jwt_util.resolve_user_id(token);
        }
        catch (const std::exception&)
        {
            try
            {
                const char* audience = std::getenv("STOCK_LAB_MCP_AUDIENCE");
                if (audience == nullptr || *audience == '\0')
                {
                    throw std::runtime_error("missing read-only token audience");
                }
                try
                {
                    user_id = jwt_util.resolve_read_only_user_id(token, audience);
                    read_only = true;
                }
                catch (const std::exception&)
                {
                    user_id = jwt_util.resolve_ai_user_id(token, audience);
                    ai_token = true;
                }
            }
            catch (const std::exception& e)
            {
                LOG_ERROR << "jwt validate failed: " << e.what();
                auto resp = dto::JsonResult::fail(dto::ResultCode::AuthError);
                resp->setStatusCode(drogon::k401Unauthorized);
                fcb(resp);
                return;
            }
        }

        if (read_only)
        {
            const std::string path = req->path();
            const bool allowed_path = path == "/api/position-snapshot/list" ||
                path == "/api/transaction/plan/list" ||
                path == "/api/transaction/record/list" ||
                path == "/api/transaction/record/list-by-plan" ||
                path == "/api/transaction/record/statistic";
            if (req->method() != drogon::Get || !allowed_path)
            {
                auto resp = dto::JsonResult::fail(dto::ResultCode::AuthError);
                resp->setStatusCode(drogon::k403Forbidden);
                fcb(resp);
                return;
            }
        }
        if (ai_token)
        {
            const std::string path = req->path();
            const bool allowed_read_path = path == "/api/position-snapshot/list" ||
                path == "/api/transaction/plan/list" ||
                path == "/api/transaction/record/list" ||
                path == "/api/transaction/record/list-by-plan" ||
                path == "/api/transaction/record/statistic";
            const bool allowed_write = req->method() == drogon::Post &&
                path == "/api/transaction/record";
            if (!allowed_write && !(req->method() == drogon::Get && allowed_read_path))
            {
                auto resp = dto::JsonResult::fail(dto::ResultCode::AuthError);
                resp->setStatusCode(drogon::k403Forbidden);
                fcb(resp);
                return;
            }
        }

        req->attributes()->insert("userId", user_id);
        fccb();
    }
}
