//
// Created by yuzhang on 2026/10/5.
//
#pragma once
#include <optional>
#include <regex>
#include <string>
#include <drogon/HttpRequest.h>

namespace dto
{
    struct LoginDto
    {
        std::string email;
        std::string verify_code;

        std::optional<std::string> validate() const
        {
            if (email.empty())
            {
                return "邮箱不能为空";
            }
            static const std::regex email_regex(
            R"(^[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}$)");
            if (!std::regex_match(email, email_regex))
            {
                return "邮箱格式不合法";
            }

            return std::nullopt;
        }
    };
}

namespace drogon
{
    template<>
    inline dto::LoginDto fromRequest(const HttpRequest& req)
    {
        std::shared_ptr<Json::Value> json = req.getJsonObject();
        dto::LoginDto login_dto;
        if (json)
        {
            login_dto.email = (*json)["email"].asString();
            login_dto.verify_code = (*json)["verifyCode"].asString();
        }
        return login_dto;
    }
}
