#include "UserCtrl.h"

#include <cstdlib>
#include <chrono>
#include <string>

#include "utils/JwtUtils.h"

using namespace controller;

// Add definition of your processing function here
void UserCtrl::send_verify_code(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback, dto::LoginDto&& login_dto)
{
    auth_service_.send_verify_code(std::move(login_dto), std::move(callback));
}

void UserCtrl::login(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
    dto::LoginDto&& login_dto)
{
    auth_service_.verify_code(std::move(login_dto), std::move(callback));
}

void UserCtrl::create_ai_token(const HttpRequestPtr& req,
                               std::function<void(const HttpResponsePtr&)>&& callback)
{
    try
    {
        const auto user_id_text = req->attributes()->get<std::string>("userId");
        const int64_t user_id = std::stoll(user_id_text);
        const char* audience_env = std::getenv("STOCK_LAB_MCP_AUDIENCE");
        if (audience_env == nullptr || *audience_env == '\0')
        {
            LOG_ERROR << "STOCK_LAB_MCP_AUDIENCE is not configured";
            callback(dto::JsonResult::fail(dto::ResultCode::InternalError));
            return;
        }

        const auto expire_at = std::chrono::system_clock::now() +
            std::chrono::milliseconds(util::JwtUtil::k_expiration_time_mills);
        util::JwtUtil jwt_util;
        Json::Value data;
        data["accessToken"] = jwt_util.create_ai_token(user_id, expire_at, audience_env);
        data["expireAt"] = Json::Int64(std::chrono::duration_cast<std::chrono::milliseconds>(
            expire_at.time_since_epoch()).count());
        data["scope"] = "portfolio:read portfolio:write";
        callback(dto::JsonResult::ok(data));
    }
    catch (const std::exception& e)
    {
        LOG_ERROR << "failed to issue AI token: " << e.what();
        callback(dto::JsonResult::fail(dto::ResultCode::InternalError));
    }
}
