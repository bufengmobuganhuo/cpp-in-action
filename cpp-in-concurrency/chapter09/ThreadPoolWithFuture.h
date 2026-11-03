//
// Created by zhangyu on 2026/11/2.
//
// 可以返回Future的线程池
//

#pragma once
#include <atomic>
#include <future>
#include <thread>
#include <bits/this_thread_sleep.h>

#include "FunctionWrapper.h"
#include "JoinThreads.h"
#include "../chapter06/ThreadSafeQueue.h"


class ThreadPoolWithFuture
{
    ThreadSafeQueue<FunctionWrapper> work_queue_;

    std::atomic_bool done;

    std::vector<std::thread> threads_;

    JoinThreads join_threads_;

    void worker_thread()
    {
        while (!done)
        {
            FunctionWrapper task;
            if (work_queue_.try_pop(task))
            {
                task();
            }
            else
            {
                std::this_thread::yield();
            }
        }
    }

public:

    ThreadPoolWithFuture(): done(false), join_threads_(threads_)
    {
        unsigned const thread_count = std::thread::hardware_concurrency();

        try
        {
            for (unsigned i = 0; i < thread_count; i++)
            {
                threads_.emplace_back(&ThreadPoolWithFuture::worker_thread, this);
            }
        }
        catch (...)
        {
            done = true;
            throw;
        }
    }

    ~ThreadPoolWithFuture()
    {
        done = true;
    }

    template<typename FunctionType>
    std::future<std::invoke_result_t<FunctionType>> submit(FunctionType f)
    {
        typedef std::invoke_result_t<FunctionType> result_type;

        std::packaged_task<result_type()> task(std::move(f));
        std::future<result_type> res(task.get_future());
        work_queue_.push(std::move(task));
        return res;
    }
};
