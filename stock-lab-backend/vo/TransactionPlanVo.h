//
// Created by yuzhang on 2026/10/7.
//

#pragma once
#include <optional>
#include <string>
#include <json/json.h>

#include "ModelAliases.h"
#include "utils/CronUtil.h"

namespace vo
{
    struct TransactionPlanVo
    {
        std::string id;
        std::string symbol;
        std::string name;
        std::string amount;
        std::string frequency;
        std::string frequency_desc;
        std::optional<int> week_day;
        std::optional<int> week_order;
        std::string remind_time;
        std::string start_date;
        std::string next_execute_time;
        bool enabled{false};

        static std::string strip_trailing_zeros(std::string value)
        {
            const auto dot_pos = value.find('.');
            if (dot_pos == std::string::npos)
            {
                return value;
            }

            while (!value.empty() && value.back() == '0')
            {
                value.pop_back();
            }
            if (!value.empty() && value.back() == '.')
            {
                value.pop_back();
            }
            return value.empty() ? "0" : value;
        }

        static std::string format_time_hh_mm(const std::string& value)
        {
            return value.size() >= 5 ? value.substr(0, 5) : value;
        }

        static std::string format_date_yyyy_mm_dd(const trantor::Date& value)
        {
            const std::string db_time = value.toDbStringLocal();
            return db_time.size() >= 10 ? db_time.substr(0, 10) : db_time;
        }

        static TransactionPlanVo from_model(const drogon_model::stock_lab::TransactionPlan& plan)
        {
            TransactionPlanVo vo;
            vo.id = std::to_string(plan.getValueOfId());
            vo.symbol = plan.getValueOfSymbol();

            if (plan.getAmount())
            {
                vo.amount = strip_trailing_zeros(plan.getValueOfAmount());
            }
            if (plan.getFrequency())
            {
                vo.frequency = plan.getValueOfFrequency();
            }
            if (plan.getFrequencyDesc())
            {
                vo.frequency_desc = plan.getValueOfFrequencyDesc();
            }
            if (plan.getWeekDay())
            {
                vo.week_day = plan.getValueOfWeekDay();
            }
            if (plan.getWeekOrder())
            {
                vo.week_order = plan.getValueOfWeekOrder();
            }
            if (plan.getCron())
            {
                vo.next_execute_time = util::next_execution_time(plan.getValueOfCron());
            }
            if (plan.getRemindTime())
            {
                vo.remind_time = format_time_hh_mm(plan.getValueOfRemindTime());
            }
            if (plan.getStartDate())
            {
                vo.start_date = format_date_yyyy_mm_dd(*plan.getStartDate());
            }
            if (plan.getStatus())
            {
                vo.enabled = plan.getValueOfStatus() == "ENABLED";
            }

            return vo;
        }

        Json::Value to_json() const
        {
            Json::Value root;
            root["id"] = id;
            root["symbol"] = symbol;

            if (!name.empty())
            {
                root["name"] = name;
            }
            if (!amount.empty())
            {
                root["amount"] = amount;
            }
            if (!frequency.empty())
            {
                root["frequency"] = frequency;
            }
            if (!frequency_desc.empty())
            {
                root["frequencyDesc"] = frequency_desc;
            }
            if (week_day.has_value())
            {
                root["weekDay"] = week_day.value();
            }
            if (week_order.has_value())
            {
                root["weekOrder"] = week_order.value();
            }
            if (!remind_time.empty())
            {
                root["remindTime"] = remind_time;
            }
            if (!start_date.empty())
            {
                root["startDate"] = start_date;
            }
            if (!next_execute_time.empty())
            {
                root["nextExecuteTime"] = next_execute_time;
            }

            root["enabled"] = enabled;
            return root;
        }
    };
}
