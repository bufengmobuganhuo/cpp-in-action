//
// Created by zhangyu on 2026/10/23.
//
// 使用信号量和锁实现的线程安全队列
//

#include "ThreadSafeQueue.h"

template <typename T>
ThreadSafeQueue<T>::ThreadSafeQueue()
{

}

template <typename T>
void ThreadSafeQueue<T>::push(T new_value)
{
    std::shared_ptr<T> ptr = std::make_shared<T>(std::move(new_value));
    std::lock_guard<std::mutex> lock_guard(mutex_);
    data_queue_.push(ptr);
    data_cond_.notify_one();
}

template <typename T>
std::shared_ptr<T> ThreadSafeQueue<T>::wait_and_pop()
{
    std::unique_lock<std::mutex> unique_lock(mutex_);
    data_cond_.wait(unique_lock, [this]{return !data_queue_.empty();});
    std::shared_ptr<T> value = data_queue_.front();
    data_queue_.pop();
    return value;
}

template <typename T>
void ThreadSafeQueue<T>::wait_and_pop(T& value)
{
    std::unique_lock<std::mutex> unique_lock(mutex_);
    data_cond_.wait(unique_lock, [this]{return !data_queue_.empty();});
    value = std::move(*data_queue_.front());
    data_queue_.pop();
}

template <typename T>
std::shared_ptr<T> ThreadSafeQueue<T>::try_pop()
{
    std::lock_guard<std::mutex> lock_guard(mutex_);
    if (data_queue_.empty())
    {
        return std::shared_ptr<T>{};
    }
    std::shared_ptr<T> res = data_queue_.front();
    data_queue_.pop();
    return res;
}

template <typename T>
bool ThreadSafeQueue<T>::try_pop(T& value)
{
    std::lock_guard<std::mutex> lock_guard(mutex_);
    if (data_queue_.empty())
    {
        return false;
    }
    value = std::move(*data_queue_.front());
    data_queue_.pop();
    return true;
}

template <typename T>
bool ThreadSafeQueue<T>::empty() const
{
    std::lock_guard<std::mutex> lock_guard(mutex_);
    return data_queue_.empty();
}
