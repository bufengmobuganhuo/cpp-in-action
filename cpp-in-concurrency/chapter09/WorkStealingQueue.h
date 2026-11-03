//
// Created by zhangyu on 2026/11/2.
//

#pragma once
#include <deque>
#include <mutex>

#include "FunctionWrapper.h"


class WorkStealingQueue
{
private:
    typedef FunctionWrapper data_type_;
    std::deque<data_type_> the_queue_;
    mutable std::mutex the_mutex_;
public:
    WorkStealingQueue(){}
    WorkStealingQueue(const WorkStealingQueue&) = delete;
    WorkStealingQueue& operator=(const WorkStealingQueue&) = delete;

    void push(data_type_ data)
    {
        std::lock_guard<std::mutex> lock(the_mutex_);
        the_queue_.push_front(std::move(data));
    }

    bool empty() const
    {
        std::lock_guard<std::mutex> lock_guard(the_mutex_);
        return the_queue_.empty();
    }

    bool try_pop(data_type_& res)
    {
        std::lock_guard<std::mutex> lock_guard(the_mutex_);
        if (the_queue_.empty())
        {
            return false;
        }
        res = std::move(the_queue_.front());
        the_queue_.pop_front();
        return true;
    }

    bool try_steal(data_type_& res)
    {
        std::lock_guard<std::mutex> lock_guard(the_mutex_);
        if (the_queue_.empty())
        {
            return false;
        }
        res = std::move(the_queue_.back());
        the_queue_.pop_back();
        return true;
    }
};
