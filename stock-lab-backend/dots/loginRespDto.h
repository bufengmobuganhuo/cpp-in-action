//
// Created by yuzhang on 2026/10/5.
//

#pragma once
#include <string>

namespace dto
{
    struct LoginRespDto
    {
        std::string token;
        int64_t expire_at{0};

        Json::Value to_json() const
        {
            Json::Value root;
            root["token"] = token;
            root["expireAt"] = Json::Int64(expire_at);
            return root;
        }
    };
}
