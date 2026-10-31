//
// Created by yuzhang on 2026/10/25.
//

#pragma once
#include <atomic>
#include <memory>

template<typename T>
class ThreadSafeLockFreeStack
{
private:
    struct Node
    {
        std::shared_ptr<T> data_;
        Node* next_; // 因为方法调用完后这个节点还是得存在，因此要在堆上分配，即用指针

        Node(const T& data) : data_(std::make_shared<T>(data)), next_(nullptr)
        {
        }
    };

    std::atomic<Node*> head;
    // 当前正在执行pop操作的线程数
    std::atomic<unsigned> threads_in_pop;
    // 待删除链表
    std::atomic<Node*> to_be_deleted_;
    // 将一个链表放入“待删除链表”
    void chain_pending_nodes(Node* head)
    {
        Node* tail = head;
        while (Node* const next = tail->next_)
        {
            tail = next;
        }
        // 此时找到了待放入待删除链表的头尾节点，把这个链表链接到待删除链表的头部
        tail->next_ = to_be_deleted_;
        while (!to_be_deleted_.compare_exchange_weak(tail->next_, head)){};
    }
    // 将一个节点放入“待删除链表”
    void chain_pending_node(Node* node)
    {
        node->next_ = to_be_deleted_;
        while (!to_be_deleted_.compare_exchange_weak(node->next_, node)){};
    }
    void delete_nodes(Node* nodes)
    {
        while (nodes)
        {
            Node* next = nodes->next_;
            delete nodes;
            nodes = next;
        }
    }
    // 尝试回收
    void try_reclaim(Node* old_head)
    {
        // 1 判断当前是否“看起来”是唯一调用pop()的线程
        if (threads_in_pop == 1)
        {
            // 2 此时 threads_in_pop == 1。当前没有其他 pop 线程正在执行，
            // 因此 old_head 不会被其他线程访问，可以安全删除。
            // 之后新进入的 pop 线程无法从 head 访问已摘下的 old_head。
            delete old_head;
            // 3 原子地获取待删除链表
            Node* nodes_to_delete = to_be_deleted_.exchange(nullptr);
            if (!--threads_in_pop) // 4 判断当前是否唯一调用pop()的线程
            {
                delete_nodes(nodes_to_delete); // 5 删除节点
            }
            else if (nodes_to_delete) // 6
            {
                chain_pending_nodes(nodes_to_delete);
            }
        }
        else
        {
            chain_pending_node(old_head); // 7
            --threads_in_pop;
        }
    }
public:
    void push(const T& value)
    {
        // 常量指针，指针不可修改，但是它指向的内容可以修改
        Node* const new_node = new Node(value);
        new_node->next_ = head.load();
        // 如果比较失败，new_node->next_会被填充为head的新值，从而可以一直尝试下去，直到一次成功
        while (!head.compare_exchange_weak(new_node->next_, new_node));
    }

    std::shared_ptr<T> pop()
    {
        // 计数+1
        ++threads_in_pop;
        Node* old_head = head.load();
        while (old_head && !head.compare_exchange_weak(old_head, old_head->next_)){};
        std::shared_ptr<T> res;
        if (old_head)
        {
            // 将old_head->data_节点的所有权交给res
            res.swap(old_head->data_);
        }
        // 尝试回收节点
        try_reclaim(old_head);
        return res;
    }
};
