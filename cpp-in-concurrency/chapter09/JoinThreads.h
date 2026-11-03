//
// Created by zhangyu on 2026/11/2.
//

#pragma once
#include <thread>
#include <vector>


class JoinThreads
{
    std::vector<std::thread>& threads_;
public:
    explicit JoinThreads(std::vector<std::thread>& threads): threads_(threads){}

    ~JoinThreads()
    {
        for (auto & thread : threads_)
        {
            if (thread.joinable())
            {
                thread.join();
            }
        }
    }
};
