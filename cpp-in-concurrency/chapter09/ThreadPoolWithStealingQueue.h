//
// Created by zhangyu on 2026/11/2.
//
// 带窃取队列的线程池
//

#pragma once
#include <atomic>
#include <future>
#include <memory>
#include <thread>

#include "FunctionWrapper.h"
#include "JoinThreads.h"
#include "WorkStealingQueue.h"
#include "../chapter06/ThreadSafeQueue.h"


class ThreadPoolWithStealingQueue
{
    std::atomic_bool done;

    ThreadSafeQueue<FunctionWrapper> pool_work_queue_;

    std::vector<std::unique_ptr<WorkStealingQueue>> queues_;

    std::vector<std::thread> threads;

    JoinThreads join_threads_;

    static thread_local WorkStealingQueue* thread_local_work_queue_;

    // 当前线程持有的local_queue的索引号
    static thread_local unsigned my_index_;

    void worker_thread(unsigned my_index)
    {
        my_index_ = my_index;
        thread_local_work_queue_ = queues_[my_index].get();
        while (!done)
        {
            run_pending_task();
        }
    }

    bool pop_task_from_thread_local_queue(FunctionWrapper& task)
    {
        return thread_local_work_queue_ && thread_local_work_queue_->try_pop(task);
    }

    bool pop_task_from_pool_queue(FunctionWrapper& task)
    {
        return pool_work_queue_.try_pop(task);
    }

    bool steal_task_from_other_thread_queue(FunctionWrapper& task)
    {
        for (unsigned i = 0; i < queues_.size(); i++)
        {
            unsigned const index = (my_index_ + i + 1) % queues_.size();
            if (queues_[index]->try_steal(task))
            {
                return true;
            }
        }
        return false;
    }

public:

    ThreadPoolWithStealingQueue(): done(false), join_threads_(threads)
    {
        unsigned const thread_cnt = std::thread::hardware_concurrency();
        try
        {
            for (unsigned i = 0; i < thread_cnt; i++)
            {
                queues_.push_back(std::make_unique<WorkStealingQueue>());
                threads.emplace_back(&ThreadPoolWithStealingQueue::worker_thread, this, i);
            }
        }
        catch (...)
        {
            done = true;
            throw;
        }
    }

    ~ThreadPoolWithStealingQueue()
    {
        done = false;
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

    void run_pending_task()
    {
        FunctionWrapper task;
        if (pop_task_from_thread_local_queue(task) ||
            pop_task_from_pool_queue(task) ||
            steal_task_from_other_thread_queue(task))
        {
            task();
        }
        else
        {
            std::this_thread::yield();
        }
    }
};
