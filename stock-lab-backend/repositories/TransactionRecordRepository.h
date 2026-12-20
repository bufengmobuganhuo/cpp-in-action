//
// Created by yuzhang on 2026/10/6.
//

#pragma once
#include <optional>
#include <drogon/orm/Exception.h>

#include "BaseRepository.h"
#include "ModelAliases.h"

namespace repository
{
    class TransactionRecordRepository : public BaseRepository
    {
    public:
        using Record = drogon_model::stock_lab::TransactionRecord;
        struct SymbolSummary
        {
            std::string symbol;
            size_t transaction_count;
            std::string total_buy_amount;
            std::string total_sell_amount;
            std::string total_buy_qty;
            std::string total_sell_qty;
            std::string commission;
        };

        static void insert(const Record& record, std::function<void()> on_success,
                           std::function<void(const drogon::orm::DrogonDbException&)> on_error);
        static void select_by_plan_id(int64_t user_id, int64_t plan_id, int page_num, int page_size,
                                      std::function<void(std::vector<Record>, size_t)> on_success,
                                      std::function<void(const drogon::orm::DrogonDbException&)> on_error);
        // 回调依次返回当页明细、id < last_id 的记录数和整个查询区间按股票分组的汇总。
        static void select_by_page(const std::string& filled_since, const std::string& filled_to, int64_t user_id,
                                   std::optional<int64_t> plan_id, const std::string& symbol,
                                   int64_t last_id, int page_size,
                                   std::function<void(std::vector<Record>, size_t, std::vector<SymbolSummary>)> on_success,
                                   std::function<void(const drogon::orm::DrogonDbException&)> on_error);
        static void delete_by_symbol(const std::string& symbol, int64_t user_id,
                                     std::function<void()> on_success,
                                     std::function<void(const drogon::orm::DrogonDbException&)> on_error);
        static void count_by_plan_id(int64_t user_id, int64_t plan_id, std::function<void(size_t)> on_success,
                                     std::function<void(const drogon::orm::DrogonDbException&)> on_error);
        static void statistics_by_plan_id(int64_t user_id, int64_t plan_id,
                                          std::function<void(size_t, std::string, std::string, std::string)> on_success,
                                          std::function<void(const drogon::orm::DrogonDbException& e)> on_error);
    };
}
