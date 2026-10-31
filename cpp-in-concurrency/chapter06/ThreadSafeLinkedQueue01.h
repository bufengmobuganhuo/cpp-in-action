//
// Created by yuzhang on 2026/10/24.
//

#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

template<typename T>
class ThreadSafeLinkedQueue01
{
private:
    struct Node
    {
        std::shared_ptr<T> data;
        std::unique_ptr<Node> next;
    };
    // 当head销毁时，next也会跟着销毁，从而可以实现节点沿着链表逐个销毁
    std::unique_ptr<Node> head_;
    // tail不应该拥有节点，tail主要是为了快速定位尾部，它内部没有next，并且如果tail==head，会造成重复释放
    Node* tail_;
    std::mutex head_mutex_;
    std::mutex tail_mutex_;
    std::condition_variable data_cond_;
    Node* get_tail();
    std::unique_lock<std::mutex> wait_for_data();
    std::unique_ptr<Node> pop_head();
    std::unique_ptr<Node> wait_pop_head(T& value);
public:
    ThreadSafeLinkedQueue01();
    ThreadSafeLinkedQueue01(const ThreadSafeLinkedQueue01&) = delete;
    ThreadSafeLinkedQueue01& operator=(const ThreadSafeLinkedQueue01&) = delete;
    std::shared_ptr<T> try_pop();
    void push(T value); // 这里使用值传递，这样接收到的参数和外部没关系，那就可以在内部随意move等
    std::shared_ptr<T> wait_and_pop();
    void wait_and_pop(T& value);
    bool try_pop(T& value);
};

template <typename T>
ThreadSafeLinkedQueue01<T>::ThreadSafeLinkedQueue01()
    : head_(std::make_unique<Node>()), tail_(head_.get())
{}

template <typename T>
std::shared_ptr<T> ThreadSafeLinkedQueue01<T>::try_pop()
{
    std::lock_guard<std::mutex> head_lock(head_mutex_);
    if (head_.get() == get_tail())
        return nullptr;

    std::unique_ptr<Node> old_head = std::move(head_);
    head_ = std::move(old_head->next);
    return old_head->data;
}

template <typename T>
void ThreadSafeLinkedQueue01<T>::push(T value)
{
    std::shared_ptr<T> new_data = std::make_shared<T>(std::move(value));
    std::unique_ptr<Node> new_node = std::make_unique<Node>();
    Node* const new_tail = new_node.get();
    {
        std::lock_guard<std::mutex> tail_lock(tail_mutex_);
        tail_->data = std::move(new_data);
        tail_->next = std::move(new_node);
        tail_ = new_tail;
    }
    data_cond_.notify_one();
}

template <typename T>
std::shared_ptr<T> ThreadSafeLinkedQueue01<T>::wait_and_pop()
{
    std::unique_lock<std::mutex> head_lock(head_mutex_);
    data_cond_.wait(head_lock, [this] { return head_.get() != get_tail(); });

    std::unique_ptr<Node> old_head = std::move(head_);
    head_ = std::move(old_head->next);
    return old_head->data;
}

template <typename T>
std::unique_lock<std::mutex> ThreadSafeLinkedQueue01<T>::wait_for_data()
{
    std::unique_lock<std::mutex> head_lock(head_mutex_);
    data_cond_.wait(head_lock, [this] { return head_.get() != get_tail(); });
    return head_lock;
}

template <typename T>
std::unique_ptr<typename ThreadSafeLinkedQueue01<T>::Node>
ThreadSafeLinkedQueue01<T>::pop_head()
{
    std::unique_ptr<Node> old_head = std::move(head_);
    head_ = std::move(old_head->next);
    return old_head;
}

template <typename T>
std::unique_ptr<typename ThreadSafeLinkedQueue01<T>::Node>
ThreadSafeLinkedQueue01<T>::wait_pop_head(T& value)
{
    std::unique_lock<std::mutex> head_lock(wait_for_data());
    value = std::move(*head_->data);
    return pop_head();
}

template <typename T>
void ThreadSafeLinkedQueue01<T>::wait_and_pop(T& value)
{
    std::unique_ptr<Node> old_head = wait_pop_head(value);
}

template <typename T>
bool ThreadSafeLinkedQueue01<T>::try_pop(T& value)
{
    std::lock_guard<std::mutex> head_lock(head_mutex_);
    if (head_.get() == get_tail())
        return false;

    value = std::move(*head_->data);
    pop_head();
    return true;
}

template <typename T>
typename ThreadSafeLinkedQueue01<T>::Node* ThreadSafeLinkedQueue01<T>::get_tail()
{
    std::lock_guard<std::mutex> tail_lock(tail_mutex_);
    return tail_;
}
