//
// Created by yuzhang on 2026/10/6.
//

#pragma once
#include <string>

#include "ModelAliases.h"
#include "dots/JsonResult.h"

namespace vo
{
    struct PositionSnapshotDetailVo
    {
        std::string id;
        std::string symbol;
        std::string description;

        std::string diluted_cost;
        std::string position_quantity;
        std::string net_investment_amount;
        std::string commission;
        std::string ratio;
        std::string latest_price;
        std::string total_profit;
        std::string cumulative_profit;
        std::string ref_return_rate;
        std::string true_return_rate;

        std::string created_at;
        std::string updated_at;

        static PositionSnapshotDetailVo from_model(
            const drogon_model::stock_lab::PositionSnapshot& position_snapshot)
        {
            PositionSnapshotDetailVo vo;
            vo.id = std::to_string(position_snapshot.getValueOfId());
            vo.symbol = position_snapshot.getValueOfSymbol();
            vo.description = position_snapshot.getValueOfDescription();
            vo.position_quantity = position_snapshot.getValueOfPositionQuantity();
            vo.commission = position_snapshot.getValueOfCommission();

            if (position_snapshot.getCreatedAt())
            {
                vo.created_at = position_snapshot.getCreatedAt()->toDbStringLocal();
            }
            if (position_snapshot.getUpdatedAt())
            {
                vo.updated_at = position_snapshot.getUpdatedAt()->toDbStringLocal();
            }

            return vo;
        }

        Json::Value to_json() const
        {
            Json::Value root;
            root["id"] = id;
            root["symbol"] = symbol;
            root["description"] = description;
            root["dilutedCost"] = diluted_cost;
            root["positionQuantity"] = position_quantity;
            root["netInvestmentAmount"] = net_investment_amount;
            root["commission"] = commission;
            root["ratio"] = ratio;
            root["latestPrice"] = latest_price;
            root["totalProfit"] = total_profit;
            root["cumulativeProfit"] = cumulative_profit;
            root["refReturnRate"] = ref_return_rate;
            root["trueReturnRate"] = true_return_rate;
            root["createdAt"] = created_at;
            root["updatedAt"] = updated_at;
            return root;
        }
    };
}
