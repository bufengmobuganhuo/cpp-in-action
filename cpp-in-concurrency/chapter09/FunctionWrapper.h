//
// Created by zhangyu on 2026/11/2.
//

#pragma once
#include <memory>


class FunctionWrapper
{
    struct ImplBase
    {
        virtual void call() = 0;
        virtual ~ImplBase() {}
    };

    std::unique_ptr<ImplBase> impl_;

    template<typename F>
    struct ImplType: ImplBase
    {
        F f_;
        ImplType(F&& f): f_(std::move(f)){}
        void call() override
        {
            f_();
        };
    };

public:

    FunctionWrapper(){}

    template<typename F>
    FunctionWrapper(F&& f): impl_(new ImplType<F>(std::forward<F>(f))){}

    void operator()()
    {
        impl_->call();
    }

    FunctionWrapper& operator=(FunctionWrapper&& other)
 noexcept     {
        impl_ = std::move(other.impl_);
        return *this;
    }

    FunctionWrapper(const FunctionWrapper&) = delete;
    FunctionWrapper(FunctionWrapper&) = delete;
    FunctionWrapper& operator=(const FunctionWrapper&) = delete;
};
