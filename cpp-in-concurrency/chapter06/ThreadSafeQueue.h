//
// Created by zhangyu on 2026/10/23.
//

#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <queue>


template <typename T>
class ThreadSafeQueue
{
public:
    ThreadSafeQueue();
    void wait_and_pop(T& value);
    bool try_pop(T& value);
    std::shared_ptr<T> wait_and_pop();
    std::shared_ptr<T> try_pop();
    void push(T new_value);
    bool empty() const;
private:
    mutable std::mutex mutex_;
    std::queue<std::shared_ptr<T>> data_queue_;
    std::condition_variable data_cond_;
};
