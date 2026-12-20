//
// Created by yuzhang on 2026/10/11.
//

#pragma once

#include <optional>
#include <regex>
#include <string>

#include <drogon/HttpRequest.h>

#include "ModelAliases.h"
#include "enums/OrderAction.h"
#include "utils/StringUtil.h"

namespace dto
{
    struct TransactionRecordDto
    {
        std::optional<int64_t> plan_id;
        std::string symbol;
        std::string action;
        std::string filled_price;
        std::string filled_qty;
        std::string commission{"0"};
        std::string filled_datetime;
        std::string remark;

        std::optional<std::string> validate() const
        {
            if (symbol.empty())
            {
                return "股票代码不能为空";
            }
            if (!enums::parse_order_action(action).has_value())
            {
                return "买卖方向不能为空不能为空";
            }
            if (!is_valid_decimal(filled_price))
            {
                return "成交价格不合法";
            }
            if (!is_valid_decimal(filled_qty))
            {
                return "成交数量不合法";
            }
            if (!is_valid_decimal(commission))
            {
                return "佣金不合法";
            }
            if (!filled_datetime.empty() && !is_valid_datetime(filled_datetime))
            {
                return "成交时间不合法";
            }
            if (util::utf8_length(remark) > 300)
            {
                return "备注长度不能超过300个字符";
            }
            return std::nullopt;
        }

        drogon_model::stock_lab::TransactionRecord to_model(
            const int64_t id,
            const int64_t user_id,
            const std::string& filled_amount,
            const trantor::Date& parsed_filled_datetime) const
        {
            drogon_model::stock_lab::TransactionRecord record;
            record.setId(id);
            record.setUserId(user_id);
            if (plan_id.has_value())
            {
                record.setPlanId(plan_id.value());
            }
            record.setSymbol(symbol);
            record.setAction(action);
            record.setFilledPrice(filled_price);
            record.setFilledQty(filled_qty);
            record.setFilledAmount(filled_amount);
            record.setCommission(commission);
            record.setFilledDatetime(parsed_filled_datetime);
            if (!remark.empty())
            {
                record.setRemark(remark);
            }
            record.setDeleted(0);
            return record;
        }

    private:
        static bool is_valid_decimal(const std::string& value)
        {
            if (value.empty())
            {
                return false;
            }
            static const std::regex decimal_regex(R"(^-?\d{1,10}(\.\d{1,5})?$)");
            return std::regex_match(value, decimal_regex);
        }

        static bool is_valid_datetime(const std::string& value)
        {
            static const std::regex datetime_regex(
                R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}$)"
            );
            return std::regex_match(value, datetime_regex);
        }
    };
}

namespace drogon
{
    template <>
    inline dto::TransactionRecordDto fromRequest(const HttpRequest& req)
    {
        std::shared_ptr<Json::Value> json = req.getJsonObject();
        dto::TransactionRecordDto transaction_record_dto;
        if (json)
        {
            if (json->isMember("planId") && !(*json)["planId"].isNull())
            {
                transaction_record_dto.plan_id = std::stoll((*json)["planId"].asString());
            }
            if (json->isMember("symbol") && !(*json)["symbol"].isNull())
            {
                transaction_record_dto.symbol = (*json)["symbol"].asString();
            }
            if (json->isMember("action") && !(*json)["action"].isNull())
            {
                transaction_record_dto.action = (*json)["action"].asString();
            }
            if (json->isMember("filledPrice") && !(*json)["filledPrice"].isNull())
            {
                transaction_record_dto.filled_price = (*json)["filledPrice"].asString();
            }
            if (json->isMember("filledQty") && !(*json)["filledQty"].isNull())
            {
                transaction_record_dto.filled_qty = (*json)["filledQty"].asString();
            }
            if (json->isMember("commission") && !(*json)["commission"].isNull())
            {
                transaction_record_dto.commission = (*json)["commission"].asString();
            }
            if (json->isMember("filledDateTime") && !(*json)["filledDateTime"].isNull())
            {
                transaction_record_dto.filled_datetime = (*json)["filledDateTime"].asString();
            }
            if (json->isMember("remark") && !(*json)["remark"].isNull())
            {
                transaction_record_dto.remark = (*json)["remark"].asString();
            }
        }
        return transaction_record_dto;
    }
}
