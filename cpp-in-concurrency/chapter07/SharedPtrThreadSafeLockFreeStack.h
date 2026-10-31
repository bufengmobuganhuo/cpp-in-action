//
// Created by yuzhang on 2026/10/26.
//

#pragma once
#include <memory>

template<typename T>
class SharedPtrThreadSafeLockFreeStack
{
private:
    struct Node
    {
        std::shared_ptr<T> data_;
        std::shared_ptr<T> next_;
        Node(std::shared_ptr<T> data): data_(data), next_(nullptr){}
    };
    std::shared_ptr<T> head_;
public:

    ~SharedPtrThreadSafeLockFreeStack()
    {
        while (pop()){}
    }

    void push(const T& value)
    {
        std::shared_ptr<Node> new_node = std::make_shared<Node>(value);
        new_node->next_ = std::atomic_load(&head_);
        while (!std::atomic_compare_exchange_weak(&head_, &new_node->next_, &new_node)){}
    }

    std::shared_ptr<T> pop()
    {
        std::shared_ptr<Node> old_head = std::atomic_load(&head_);
        while (old_head && !std::atomic_compare_exchange_weak(&head_, &old_head, &old_head->next_)) {}
        if (old_head)
        {
            std::atomic_store(&old_head->next_, std::shared_ptr<Node>());
            return old_head->data_;
        }
        return std::shared_ptr<T>();
    }
};
