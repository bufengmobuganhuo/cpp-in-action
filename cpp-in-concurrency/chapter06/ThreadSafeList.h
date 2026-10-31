//
// Created by yuzhang on 2026/10/24.
//

#pragma once
#include <memory>
#include <mutex>

template<typename T>
class ThreadSafeList
{
private:
    struct Node
    {
        std::shared_ptr<T> data;
        std::unique_ptr<Node> next;
        std::mutex mutex_;

        Node(): next(){}
        Node(const T& value): data(std::make_shared<T>(value)){}
    };

    Node head;
public:
    ThreadSafeList(){};
    ~ThreadSafeList(){}

    ThreadSafeList(const ThreadSafeList&) = delete;
    ThreadSafeList& operator=(const ThreadSafeList&) = delete;

    void push_front(const T& value)
    {
        std::unique_ptr<Node> new_node = std::make_unique<Node>(value);
        std::lock_guard<std::mutex> lk(head.mutex_);
        new_node->next = std::move(head.next);
        head.next = std::move(new_node);
    }

    template<typename Function>
    void for_each(Function f)
    {
        Node* current = &head;
        std::unique_lock<std::mutex> lock(current->mutex_);
        while (const Node* next = current->next.get())
        {
            std::unique_lock<std::mutex> next_lock(next->mutex_);
            // 当前节点已经获取到，和上一个节点没关系了
            lock.unlock();

            f(*next->data);

            current = next;
            lock = std::move(next_lock);
        }
    }

    template<typename Predicate>
    std::shared_ptr<T> find_first_if(Predicate predicate)
    {
        Node* cur = &head;
        std::unique_lock<std::mutex> lock(cur->mutex_);
        while (const Node* next = cur->next.get())
        {
            std::unique_lock<std::mutex> next_lock(next->mutex_);
            lock.unlock();

            if (predicate(*next->data))
            {
                return next->data;
            }
            cur = next;
            lock = std::move(next_lock);
        }
        return std::shared_ptr<T>();
    }

    template<typename Predicate>
    void remove_if(Predicate predicate)
    {
        Node* cur = &head;
        std::unique_lock<std::mutex> lock(cur->mutex_);
        while (Node* next = cur->next.get())
        {
            std::unique_lock<std::mutex> next_lock(next->mutex_);
            if (predicate(*next->data))
            {
                // unique_ptr无法被重复赋值，因此这里先move
                std::unique_ptr<Node> old_next = std::move(cur->next);
                cur->next = std::move(next->next);
                next_lock.unlock();
            }
            else
            {
                lock.unlock();
                cur = next;
                lock = std::move(next_lock);
            }
        }
    }
};
