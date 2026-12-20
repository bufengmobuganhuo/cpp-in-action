//
// Created by yuzhang on 2026/12/20.
//

#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <json/value.h>

namespace vo
{
    struct TransactionRecordSummaryVo
    {
        std::size_t total_transaction_count{0}; // 交易次数
        std::string total_buy_amount; // 总买入金额
        std::string total_buy_qty; // 总买入数量
        std::string total_sell_amount; // 总卖出金额
        std::string total_sell_qty; // 总卖出数量
        std::string net_qty; // 净买入数量
        std::string net_investment_amount; // 净投入资金
        std::string commission; // 佣金成本
        std::optional<std::string> current_market_value;
        std::optional<std::string> total_profit;
        std::optional<std::string> ref_return_rate;
        std::optional<std::string> true_return_rate;

        Json::Value to_json() const
        {
            Json::Value root;
            root["transactionCount"] = Json::UInt64(total_transaction_count);
            root["totalBuyAmount"] = total_buy_amount;
            root["totalSellAmount"] = total_sell_amount;
            root["netInvestmentAmount"] = net_investment_amount;
            root["commission"] = commission;
            root["totalBuyQty"] = total_buy_qty;
            root["totalSellQty"] = total_sell_qty;
            root["netQty"] = net_qty;
            root["currentMarketValue"] = current_market_value ? Json::Value(*current_market_value) : Json::Value();
            root["totalProfit"] = total_profit ? Json::Value(*total_profit) : Json::Value();
            root["refReturnRate"] = ref_return_rate ? Json::Value(*ref_return_rate) : Json::Value();
            root["trueReturnRate"] = true_return_rate ? Json::Value(*true_return_rate) : Json::Value();
            return root;
        }
    };
}
