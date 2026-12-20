//
// Created by yuzhang on 2026/10/7.
//

#include "TransactionRecordService.h"

#include <drogon/HttpAppFramework.h>
#include <trantor/utils/ConcurrentTaskQueue.h>

#include "dots/JsonResult.h"
#include "dots/PageResult.h"
#include "enums/OrderAction.h"
#include "enums/PositionStatus.h"
#include "repositories/TransactionPlanRepository.h"
#include "repositories/TransactionRecordRepository.h"
#include "utils/Math.h"
#include "utils/Snowflake.h"
#include "utils/TimeUtil.h"
#include "vo/TransactionRecordSummaryVo.h"
#include "vo/TransactionRecordVo.h"
#include "vo/TransactionStatisticsVo.h"

void service::TransactionRecordService::add_transaction_record(const dto::TransactionRecordDto& transaction_record_dto,
                                                               int64_t user_id, ResponseCallback callback)
{
    auto callback_ptr = std::make_shared<ResponseCallback>(std::move(callback));
    auto record_ptr = std::make_shared<dto::TransactionRecordDto>(transaction_record_dto);
    check(user_id, transaction_record_dto,
          [this, callback_ptr, record_ptr, user_id](bool success, std::optional<std::string> msg)
          {
              if (success)
              {
                  std::optional<trantor::Date> filled_datetime = util::parse_datetime(record_ptr->filled_datetime);
                  if (!filled_datetime.has_value())
                  {
                      (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::ParamError));
                      return;
                  }

                  util::Decimal filled_qty_decimal((*record_ptr).filled_qty);
                  util::Decimal filled_price_decimal((*record_ptr).filled_price);
                  util::Decimal filled_amount = filled_price_decimal * filled_qty_decimal;
                  const int64_t id = util::Snowflake::instance().next_id();

                  drogon_model::stock_lab::TransactionRecord transaction_record = (*record_ptr).to_model(
                      id, user_id,
                      util::format_decimal(filled_amount),
                      filled_datetime.value());

                  auto db_client = drogon::app().getDbClient();
                  db_client->newTransactionAsync(
                      [this, callback_ptr, record_ptr, transaction_record = std::move(transaction_record), user_id](
                      const std::shared_ptr<drogon::orm::Transaction>& transaction) mutable
                      {
                          if (!transaction)
                          {
                              (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::InternalError));
                              return;
                          }

                          transaction->setCommitCallback(
                              [callback_ptr](bool committed)
                              {
                                  (*callback_ptr)(committed
                                                      ? dto::JsonResult::ok()
                                                      : dto::JsonResult::fail(dto::ResultCode::InternalError));
                              });

                          drogon::orm::Mapper<drogon_model::stock_lab::TransactionRecord> record_mapper(transaction);
                          record_mapper.insert(
                              transaction_record,
                              [this, transaction, callback_ptr, record_ptr, user_id](
                              const drogon_model::stock_lab::TransactionRecord&)
                              {
                                  drogon::orm::Mapper<drogon_model::stock_lab::PositionSnapshot> snapshot_mapper(
                                      transaction);
                                  snapshot_mapper.findBy(
                                      drogon::orm::Criteria(
                                          drogon_model::stock_lab::PositionSnapshot::Cols::_user_id,
                                          drogon::orm::CompareOperator::EQ,
                                          user_id
                                      ) &&
                                      drogon::orm::Criteria(
                                          drogon_model::stock_lab::PositionSnapshot::Cols::_status,
                                          drogon::orm::CompareOperator::EQ,
                                          enums::name(enums::HOLDING)
                                      ) &&
                                      drogon::orm::Criteria(
                                          drogon_model::stock_lab::PositionSnapshot::Cols::_symbol,
                                          drogon::orm::CompareOperator::EQ,
                                          record_ptr->symbol
                                      ),
                                      [this, transaction, callback_ptr, record_ptr, user_id](
                                      std::vector<drogon_model::stock_lab::PositionSnapshot> snapshots) mutable
                                      {
                                          std::optional<drogon_model::stock_lab::PositionSnapshot> current_snapshot;
                                          if (!snapshots.empty())
                                          {
                                              current_snapshot = snapshots.front();
                                          }

                                          const auto action = enums::parse_order_action(record_ptr->action);
                                          if (!action.has_value())
                                          {
                                              transaction->rollback();
                                              (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::ParamError));
                                              return;
                                          }

                                          drogon::orm::Mapper<drogon_model::stock_lab::PositionSnapshot> snapshot_mapper(
                                              transaction);
                                          if (action.value() == enums::SELL)
                                          {
                                              if (!current_snapshot.has_value())
                                              {
                                                  LOG_ERROR << "There is no position to sell, symbol="
                                                      << record_ptr->symbol << ", user_id=" << user_id;
                                                  transaction->rollback();
                                                  (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::ParamError));
                                                  return;
                                              }

                                              auto snapshot = current_snapshot.value();
                                              if (!update_position_snapshot_for_sell(snapshot, *record_ptr, user_id))
                                              {
                                                  transaction->rollback();
                                                  (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::ParamError));
                                                  return;
                                              }

                                              snapshot_mapper.update(
                                                  snapshot,
                                                  [transaction](size_t)
                                                  {
                                                  },
                                                  [transaction, callback_ptr, user_id](
                                                  const drogon::orm::DrogonDbException& e)
                                                  {
                                                      LOG_ERROR << "failed to update position snapshot after sell, "
                                                          << "user_id=" << user_id << ", e=" << e.base().what();
                                                      transaction->rollback();
                                                      (*callback_ptr)(dto::JsonResult::fail(
                                                          dto::ResultCode::InternalError));
                                                  });
                                              return;
                                          }

                                          auto updated_snapshot = build_or_update_position_snapshot_for_buy(
                                              current_snapshot,
                                              *record_ptr,
                                              user_id);
                                          if (!updated_snapshot.has_value())
                                          {
                                              transaction->rollback();
                                              (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::ParamError));
                                              return;
                                          }

                                          if (current_snapshot.has_value())
                                          {
                                              snapshot_mapper.update(
                                                  updated_snapshot.value(),
                                                  [transaction](size_t)
                                                  {
                                                  },
                                                  [transaction, callback_ptr, user_id](
                                                  const drogon::orm::DrogonDbException& e)
                                                  {
                                                      LOG_ERROR << "failed to update position snapshot after buy, "
                                                          << "user_id=" << user_id << ", e=" << e.base().what();
                                                      transaction->rollback();
                                                      (*callback_ptr)(dto::JsonResult::fail(
                                                          dto::ResultCode::InternalError));
                                                  });
                                          }
                                          else
                                          {
                                              snapshot_mapper.insert(
                                                  updated_snapshot.value(),
                                                  [transaction](
                                                  const drogon_model::stock_lab::PositionSnapshot&)
                                                  {
                                                  },
                                                  [transaction, callback_ptr, user_id](
                                                  const drogon::orm::DrogonDbException& e)
                                                  {
                                                      LOG_ERROR << "failed to insert position snapshot after buy, "
                                                          << "user_id=" << user_id << ", e=" << e.base().what();
                                                      transaction->rollback();
                                                      (*callback_ptr)(dto::JsonResult::fail(
                                                          dto::ResultCode::InternalError));
                                                  });
                                          }
                                      },
                                      [transaction, callback_ptr, user_id](const drogon::orm::DrogonDbException& e)
                                      {
                                          LOG_ERROR << "failed to select position snapshot, user_id="
                                              << user_id << ", e=" << e.base().what();
                                          transaction->rollback();
                                          (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::InternalError));
                                      });
                              },
                              [transaction, callback_ptr, user_id](const drogon::orm::DrogonDbException& e)
                              {
                                  LOG_ERROR << "failed to insert transaction record, user_id="
                                      << user_id << ", e=" << e.base().what();
                                  transaction->rollback();
                                  (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::InternalError));
                              });
                      });
              }
              else
              {
                  LOG_ERROR << "check failed, msg=" << msg.value_or("");
                  dto::ResultCodeInfo result_code_info;
                  dto::ResultCodeInfo default_result_info = dto::result_code_info(dto::ResultCode::ParamError);
                  result_code_info.code = default_result_info.code;
                  result_code_info.msg = msg.has_value() ? std::string_view(*msg) : default_result_info.msg;
                  result_code_info.result_code = default_result_info.result_code;
                  (*callback_ptr)(dto::JsonResult::fail(result_code_info));
              }
          });
}

vo::TransactionRecordSummaryVo service::TransactionRecordService::build_summary(
    const std::vector<repository::TransactionRecordRepository::SymbolSummary>& summaries,
    QuoteService& quote_service)
{
    vo::TransactionRecordSummaryVo summary;
    util::Decimal buy_amount = 0, sell_amount = 0, buy_qty = 0, sell_qty = 0, commission = 0;
    util::Decimal market_value = 0;
    bool prices_available = true;
    for (const auto& item : summaries)
    {
        summary.total_transaction_count += item.transaction_count;
        buy_amount += util::Decimal(item.total_buy_amount);
        sell_amount += util::Decimal(item.total_sell_amount);
        commission += util::Decimal(item.commission);
        const util::Decimal symbol_buy_qty(item.total_buy_qty);
        const util::Decimal symbol_sell_qty(item.total_sell_qty);
        buy_qty += symbol_buy_qty;
        sell_qty += symbol_sell_qty;

        // 区间净卖出按负数量估值，买卖抵消的股票无需行情。
        const util::Decimal net_qty = symbol_buy_qty - symbol_sell_qty;
        if (!prices_available || net_qty == 0)
        {
            continue;
        }
        try
        {
            const auto quote = quote_service.get_latest_quote(item.symbol);
            if (!quote || quote->latest_price <= 0)
            {
                prices_available = false;
                continue;
            }
            market_value += net_qty * quote->latest_price;
        }
        catch (const std::exception&)
        {
            LOG_WARN << "Invalid quote for symbol=" << item.symbol;
            prices_available = false;
        }
    }

    const util::Decimal net_investment = buy_amount - sell_amount + commission;
    summary.total_buy_amount = util::format_decimal(buy_amount);
    summary.total_sell_amount = util::format_decimal(sell_amount);
    summary.total_buy_qty = util::format_decimal(buy_qty);
    summary.total_sell_qty = util::format_decimal(sell_qty);
    summary.net_qty = util::format_decimal(buy_qty - sell_qty);
    summary.net_investment_amount = util::format_decimal(net_investment);
    summary.commission = util::format_decimal(commission);
    if (prices_available)
    {
        const util::Decimal profit = market_value - net_investment;
        summary.current_market_value = util::format_decimal(market_value);
        summary.total_profit = util::format_decimal(profit);
        if (buy_amount > 0)
        {
            summary.ref_return_rate = util::format_decimal(profit / buy_amount * 100);
        }
        if (net_investment > 0)
        {
            summary.true_return_rate = util::format_decimal(profit / net_investment * 100);
        }
    }
    return summary;
}

void service::TransactionRecordService::get_transaction_records(const std::string& filled_since,
                                                                const std::string& filled_to, int64_t user_id,
                                                                std::optional<int64_t> plan_id,
                                                                const std::string& symbol, int64_t last_id,
                                                                int page_size,
                                                                ResponseCallback callback)
{
    if (filled_since.empty() || filled_to.empty() || page_size <= 0)
    {
        callback(dto::JsonResult::fail(dto::ResultCode::ParamError));
        return;
    }
    std::string normalized_symbol;
    const auto first_symbol_char = symbol.find_first_not_of(" \t\r\n");
    if (first_symbol_char != std::string::npos)
    {
        const auto last_symbol_char = symbol.find_last_not_of(" \t\r\n");
        normalized_symbol = symbol.substr(first_symbol_char, last_symbol_char - first_symbol_char + 1);
        for (char& ch : normalized_symbol)
        {
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    const std::string filled_datetime_since = filled_since + " 00:00:00";
    const std::string filled_datetime_to = filled_to + " 23:59:59";
    auto callback_ptr = std::make_shared<ResponseCallback>(std::move(callback));
    repository::TransactionRecordRepository::select_by_page(
        filled_datetime_since,
        filled_datetime_to,
        user_id,
        plan_id,
        normalized_symbol,
        last_id,
        page_size,
        [page_size, callback_ptr](std::vector<drogon_model::stock_lab::TransactionRecord> rows,
                                  size_t remaining_count,
                                  std::vector<repository::TransactionRecordRepository::SymbolSummary> summaries)
        {
            dto::PageResult<vo::TransactionRecordVo> page_result;
            page_result.page_num = 1;
            page_result.page_size = page_size;
            page_result.total = remaining_count;
            page_result.data.reserve(rows.size());

            for (const auto& record : rows)
            {
                page_result.data.push_back(vo::TransactionRecordVo::from_model(record));
            }
            // 行情查询是同步调用，移出数据库回调线程。
            static QuoteService quote_service;
            static trantor::ConcurrentTaskQueue workers(2, "record-quotes");
            workers.runTaskInQueue([callback_ptr, result = page_result.to_json(),
                                    summaries = std::move(summaries)]() mutable
            {
                result["summary"] = build_summary(summaries, quote_service).to_json();
                (*callback_ptr)(dto::JsonResult::ok(result));
            });
        },
        [callback_ptr, user_id, filled_datetime_since, filled_datetime_to, plan_id, last_id](
        const drogon::orm::DrogonDbException& e)
        {
            LOG_ERROR << "failed to get transaction records, filled_since=" << filled_datetime_since
                << ", filled_to=" << filled_datetime_to
                << ", user_id=" << user_id
                << ", plan_id=" << (plan_id.has_value() ? plan_id.value() : -1)
                << ", last_id=" << last_id;
            (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::InternalError));
        }
    );
}

void service::TransactionRecordService::get_invest_statistics(int64_t plan_id, int64_t user_id, ResponseCallback callback)
{
    auto callback_ptr = std::make_shared<ResponseCallback>(std::move(callback));
    get_invest_statistics_vo(
        plan_id,
        user_id,
        [callback_ptr](vo::TransactionStatisticsVo statistics)
        {
            (*callback_ptr)(dto::JsonResult::ok(statistics.to_json()));
        },
        [callback_ptr, plan_id, user_id](const drogon::orm::DrogonDbException& e)
        {
            LOG_ERROR << "failed to get_invest_statistics, plan_id=" << plan_id
                << ", user_id=" << user_id << ", e=" << e.base().what();
            (*callback_ptr)(dto::JsonResult::fail(dto::ResultCode::InternalError));
        });
}

void service::TransactionRecordService::get_invest_statistics_vo(
    int64_t plan_id,
    int64_t user_id,
    std::function<void(vo::TransactionStatisticsVo)> on_success,
    std::function<void(const drogon::orm::DrogonDbException&)> on_error)
{
    auto on_success_ptr = std::make_shared<std::function<void(vo::TransactionStatisticsVo)>>(std::move(on_success));
    auto on_error_ptr = std::make_shared<std::function<void(const drogon::orm::DrogonDbException&)>>(std::move(on_error));
    repository::TransactionRecordRepository::statistics_by_plan_id(
        user_id, plan_id,
        [on_success_ptr, on_error_ptr, user_id, plan_id](size_t total_invest_times, std::string total_invest_amount,
                                         std::string total_invest_qty, std::string total_invest_commission)
        {
            repository::TransactionPlanRepository::select_by_plan_id(
                user_id, plan_id,
                [total_invest_times, total_invest_amount, total_invest_qty, total_invest_commission, on_success_ptr](
                drogon_model::stock_lab::TransactionPlan plan)
                {
                    util::Decimal plan_amount(plan.getValueOfAmount());
                    util::Decimal next_target_value(plan_amount * (total_invest_times + 1));
                    vo::TransactionStatisticsVo transaction_statistics_vo;
                    transaction_statistics_vo.total_invest_times = std::to_string(total_invest_times);
                    transaction_statistics_vo.total_invest_amount = util::format_decimal(
                        util::Decimal(total_invest_amount));
                    transaction_statistics_vo.total_invest_qty = util::format_decimal(util::Decimal(total_invest_qty));
                    transaction_statistics_vo.total_invest_commission = util::format_decimal(
                        util::Decimal(total_invest_commission));
                    transaction_statistics_vo.next_target_value = util::format_decimal(next_target_value);
                    (*on_success_ptr)(transaction_statistics_vo);
                },
                [on_error_ptr, plan_id, user_id](const drogon::orm::DrogonDbException& e)
                {
                    LOG_ERROR << "failed to select_by_plan_id, plan_id=" << plan_id << ", user_id=" << user_id << ", e="
                        << e.base().what();
                    (*on_error_ptr)(e);
                }
            );
        },
        [on_error_ptr, plan_id, user_id](const drogon::orm::DrogonDbException& e)
        {
            LOG_ERROR << "failed to statistics_by_plan_id, plan_id=" << plan_id << ", user_id=" << user_id;
            (*on_error_ptr)(e);
        }
    );
}

void service::TransactionRecordService::check(int64_t user_id, const dto::TransactionRecordDto& record_dto,
                                              std::function<void(bool, std::optional<std::string> msg)> check_result)
{
    std::optional<std::string> msg = record_dto.validate();
    if (msg.has_value())
    {
        check_result(false, msg);
        return;
    }
    if (!record_dto.plan_id.has_value())
    {
        check_result(true, std::nullopt);
        return;
    }
    auto check_result_ptr =
        std::make_shared<std::function<void(bool, std::optional<std::string>)>>(std::move(check_result));
    repository::TransactionPlanRepository::select_by_plan_id(
        user_id,
        record_dto.plan_id.value(),
        [check_result_ptr](drogon_model::stock_lab::TransactionPlan plan)
        {
            (*check_result_ptr)(true, std::nullopt);
        },
        [check_result_ptr, user_id, record_dto](const drogon::orm::DrogonDbException& e)
        {
            LOG_ERROR << "check failed, user_id=" << user_id
                << ", plan_id=" << record_dto.plan_id.value()
                << ", e=" << e.base().what();
            (*check_result_ptr)(false, "执行计划不存在");
        }
    );
}

bool service::TransactionRecordService::update_position_snapshot_for_sell(
    drogon_model::stock_lab::PositionSnapshot& snapshot,
    const dto::TransactionRecordDto& record_dto,
    int64_t user_id)
{
    util::Decimal position_qty(snapshot.getValueOfPositionQuantity());
    util::Decimal filled_qty(record_dto.filled_qty);
    if (position_qty < filled_qty)
    {
        LOG_ERROR << "transaction qty > position qty, symbol=" << record_dto.symbol
            << ", user_id=" << user_id;
        return false;
    }

    util::Decimal filled_price(record_dto.filled_price);
    util::Decimal commission(record_dto.commission);
    util::Decimal filled_amount = filled_price * filled_qty;
    util::Decimal total_sell_amount(snapshot.getValueOfTotalSellAmount());
    util::Decimal total_commission(snapshot.getValueOfCommission());
    util::Decimal new_position_qty = position_qty - filled_qty;

    snapshot.setTotalSellAmount(util::format_decimal(total_sell_amount + filled_amount));
    snapshot.setPositionQuantity(util::format_decimal(new_position_qty));
    snapshot.setCommission(util::format_decimal(total_commission + commission));
    snapshot.setStatus(enums::name(new_position_qty == 0 ? enums::LIQUIDATED : enums::HOLDING));
    snapshot.setUpdatedAt(trantor::Date::now());
    return true;
}

std::optional<drogon_model::stock_lab::PositionSnapshot>
service::TransactionRecordService::build_or_update_position_snapshot_for_buy(
    const std::optional<drogon_model::stock_lab::PositionSnapshot>& snapshot,
    const dto::TransactionRecordDto& record_dto,
    int64_t user_id)
{
    std::optional<dto::Contract> contract = contract_service_.get_by_symbol(record_dto.symbol);
    if (!contract.has_value())
    {
        LOG_ERROR << "Contract not found, symbol=" << record_dto.symbol
            << ", user_id=" << user_id;
        return std::nullopt;
    }

    drogon_model::stock_lab::PositionSnapshot updated_snapshot;
    if (snapshot.has_value())
    {
        updated_snapshot = snapshot.value();
    }
    else
    {
        const trantor::Date now = trantor::Date::now();
        updated_snapshot.setId(util::Snowflake::instance().next_id());
        updated_snapshot.setUserId(user_id);
        updated_snapshot.setSymbol(record_dto.symbol);
        updated_snapshot.setDescription(contract->description);
        updated_snapshot.setPositionQuantity("0.00000");
        updated_snapshot.setTotalBuyAmount("0.00000");
        updated_snapshot.setTotalSellAmount("0.00000");
        updated_snapshot.setCommission("0.00000");
        updated_snapshot.setCreatedAt(now);
        updated_snapshot.setUpdatedAt(now);
    }

    util::Decimal filled_price(record_dto.filled_price);
    util::Decimal filled_qty(record_dto.filled_qty);
    util::Decimal commission(record_dto.commission);
    util::Decimal filled_amount = filled_price * filled_qty;
    util::Decimal total_buy_amount(updated_snapshot.getValueOfTotalBuyAmount());
    util::Decimal position_qty(updated_snapshot.getValueOfPositionQuantity());
    util::Decimal total_commission(updated_snapshot.getValueOfCommission());

    updated_snapshot.setTotalBuyAmount(util::format_decimal(total_buy_amount + filled_amount));
    updated_snapshot.setPositionQuantity(util::format_decimal(position_qty + filled_qty));
    updated_snapshot.setCommission(util::format_decimal(total_commission + commission));
    updated_snapshot.setStatus(enums::name(enums::HOLDING));
    updated_snapshot.setUpdatedAt(trantor::Date::now());
    return updated_snapshot;
}
