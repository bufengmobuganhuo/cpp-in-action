//
// Created by yuzhang on 2026/10/6.
//

#pragma once
#include <cstdint>
#include <vector>
#include <json/value.h>

namespace dto
{
    template<typename T>
    struct PageResult
    {
        int page_num;
        int page_size;
        int64_t total;
        std::vector<T> data;

        [[nodiscard]] Json::Value to_json() const
        {
            Json::Value root;
            root["pageNum"] = page_num;
            root["pageSize"] = page_size;
            root["total"] = Json::Int64(total);

            Json::Value items(Json::arrayValue);
            for (const auto& item : data)
            {
                items.append(item.to_json());
            }
            root["data"] = items;
            return root;
        }
    };
}
