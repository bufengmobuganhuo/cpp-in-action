//
// Created by zhangyu on 2026/11/2.
//
// 为每个线程提供一个任务队列，以减少全局队列的锁竞争
//

#pragma once
#include <atomic>
#include <future>
#include <thread>
#include <bits/this_thread_sleep.h>

#include "FunctionWrapper.h"
#include "JoinThreads.h"
#include "../chapter06/ThreadSafeQueue.h"


class ThreadPoolWithThreadLocalQueue
{
    ThreadSafeQueue<FunctionWrapper> pool_work_queue_;

    typedef std::queue<FunctionWrapper> thread_local_queue_type_;

    // 为每个线程提供一个任务队列，以减少竞争
    static thread_local std::unique_ptr<thread_local_queue_type_> thread_local_work_queue_;

    std::atomic_bool done;

    JoinThreads join_threads_;

    std::vector<std::thread> threads_;

    void worker_thread()
    {
        thread_local_work_queue_.reset(new thread_local_queue_type_);
        while (!done)
        {
            run_pending_task();
        }
    }

public:

    ThreadPoolWithThreadLocalQueue(): done(false), join_threads_(threads_)
    {
        unsigned const thread_cnt = std::thread::hardware_concurrency();
        try
        {
            for (unsigned i = 0; i < thread_cnt; i++)
            {
                threads_.emplace_back(&ThreadPoolWithThreadLocalQueue::worker_thread, this);
            }
        }
        catch (...)
        {
            done = true;
            throw;
        }
    }

    ~ThreadPoolWithThreadLocalQueue()
    {
        done = true;
    }

    void run_pending_task()
    {
        FunctionWrapper task;
        // 优先从每个线程各自的队列中获取任务
        if (thread_local_work_queue_ && !thread_local_work_queue_->empty())
        {
            task = std::move(thread_local_work_queue_->front());
            thread_local_work_queue_->pop();
            task();
        }
        else if (pool_work_queue_.try_pop(task))
        {
            task();
        }
        else
        {
            std::this_thread::yield();
        }
    }

    template<typename FunctionType>
    std::future<std::invoke_result_t<FunctionType>> submit(FunctionType f)
    {
        typedef std::invoke_result_t<FunctionType> result_type;
        std::packaged_task<result_type()> task(f);
        std::future<result_type> res(task.get_future());
        if (thread_local_work_queue_)
        {
            thread_local_work_queue_->push(std::move(task));
        }
        else
        {
            pool_work_queue_.push(std::move(task));
        }
        return res;
    }
};
