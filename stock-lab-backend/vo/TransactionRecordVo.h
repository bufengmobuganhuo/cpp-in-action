//
// Created by yuzhang on 2026/10/10.
//

#pragma once

#include <string>
#include <json/json.h>

#include "ModelAliases.h"
#include "vo/TransactionPlanVo.h"

namespace vo
{
    struct TransactionRecordVo
    {
        std::string id;
        std::string symbol;
        std::string filled_datetime;
        std::string filled_qty;
        std::string filled_price;
        std::string action;
        std::string filled_amount;
        std::string commission;
        std::string plan_id;
        std::string remark;

        static TransactionRecordVo from_model(const drogon_model::stock_lab::TransactionRecord& record)
        {
            TransactionRecordVo vo;
            vo.id = std::to_string(record.getValueOfId());
            vo.symbol = record.getValueOfSymbol();
            vo.action = record.getValueOfAction();
            vo.filled_qty = TransactionPlanVo::strip_trailing_zeros(record.getValueOfFilledQty());
            vo.filled_price = TransactionPlanVo::strip_trailing_zeros(record.getValueOfFilledPrice());
            vo.filled_amount = TransactionPlanVo::strip_trailing_zeros(record.getValueOfFilledAmount());
            vo.commission = TransactionPlanVo::strip_trailing_zeros(record.getValueOfCommission());
            vo.plan_id = std::to_string(record.getValueOfPlanId());

            if (record.getFilledDatetime())
            {
                vo.filled_datetime = record.getFilledDatetime()->toDbStringLocal();
            }
            if (record.getRemark())
            {
                vo.remark = record.getValueOfRemark();
            }

            return vo;
        }

        Json::Value to_json() const
        {
            Json::Value root;
            root["id"] = id;
            root["symbol"] = symbol;
            root["filledDateTime"] = filled_datetime;
            root["filledQty"] = filled_qty;
            root["filledPrice"] = filled_price;
            root["action"] = action;
            root["filledAmount"] = filled_amount;
            root["commission"] = commission;
            root["planId"] = plan_id;
            root["remark"] = remark;
            return root;
        }
    };
}
