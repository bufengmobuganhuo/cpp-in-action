//
// Created by zhangyu on 2026/10/26.
//

#pragma once
#include <atomic>
#include <memory>
#include <stdexcept>
#include <thread>

constexpr unsigned max_hazard_pointers = 100;
struct HazardPointer
{
    std::atomic<std::thread::id> id_;
    std::atomic<void*> pointer_;
};
// 用于保存每个线程的风险指针，全局数组
HazardPointer hazard_pointers[max_hazard_pointers];

class HazardPointerOwner
{
private:
    HazardPointer* hp_;

public:
    HazardPointerOwner(const HazardPointerOwner&) = delete;
    HazardPointer& operator=(const HazardPointerOwner&) = delete;

    HazardPointerOwner() : hp_(nullptr)
    {
        // 实例化时从全局数组中获取一个位置，以存放当前线程的风险指针
        for (unsigned i = 0; i < max_hazard_pointers; i++)
        {
            std::thread::id old_id;
            if (hazard_pointers[i].id_.compare_exchange_strong(old_id, std::this_thread::get_id()))
            {
                hp_ = &hazard_pointers[i];
                break;
            }
        }
        if (!hp_)
        {
            // 如果没找到，说明空间不够
            throw std::runtime_error("No hazard pointers available");
        }
    }

    ~HazardPointerOwner()
    {
        // HazardPointerOwner与线程一一绑定，线程退出后自动清理，
        // 这里只需要把指针赋值成nullptr，以便其他线程再赋值
        hp_->pointer_.store(nullptr);
        hp_->id_.store(std::thread::id());
    }

    std::atomic<void*>& get_pointer()
    {
        return hp_->pointer_;
    }

    // 获取全局风险指针
    std::atomic<void*>& get_hazard_pointer_for_current_thread()
    {
        // 这里的static是多余的，因为thread_local已经保证了函数退出后hp不被销毁，
        // 这里显式写上以强调这个特性
        static thread_local HazardPointerOwner hp_owner;
        return hp_owner.get_pointer();
    }
};

template<typename T>
class HazardPointerThreadSafeStack
{
private:
    struct Node
    {
        std::shared_ptr<T> data_;
        Node* next_;
        Node(const T& data) : data_(std::make_shared<T>(data)), next_(nullptr)
        {
        }
    };

    struct RetireListNode
    {
        Node* cur_;
        RetireListNode* next_;
        RetireListNode(Node* cur): cur_(cur), next_(nullptr){}
    };

    std::atomic<RetireListNode*> to_be_deleted;

    // 检查节点是否还被保护着
    bool is_hazardous(Node* node)
    {
        for (unsigned i = 0; i < max_hazard_pointers; i++)
        {
            // pop方法的两个do-while循环中会通过hazard_pointers[i].pointer_.store()
            // 存储要被保护的Node
            if (hazard_pointers[i].pointer_.load() == node)
            {
                return true;
            }
        }
        return false;
    }

    // 尝试回收已出栈节点
    void reclaim_retired_nodes()
    {
        // exchange后，nodes的回收操作与to_be_deleted无关，因为其他线程加待回收节点都是往to_be_deleted的前面加
        // new_head --> to_be_deleted
        RetireListNode* nodes = to_be_deleted.exchange(nullptr, std::memory_order_acquire);
        while (nodes)
        {
            // 这里是单线程操作
            RetireListNode* next = nodes->next_;
            // 1 判断当前节点是否还被保护着
            if (!is_hazardous(nodes->cur_))
            {
                // 如果当前节点没有被风险指针保护，则直接删除
                delete nodes->cur_;
                delete nodes;
            }
            else
            {
                // 如果还被保护，则再次放入待删除链表
                RetireListNode* re_insert = nodes;
                re_insert->next_ = to_be_deleted.load(std::memory_order_relaxed);
                // 更新待删除链表头节点
                while (!to_be_deleted.compare_exchange_weak(re_insert->next_, re_insert));
            }
            nodes = next;
        }
    }

    std::atomic<Node> head_;
public:
    HazardPointerThreadSafeStack(): head_(nullptr){}
    ~HazardPointerThreadSafeStack()
    {
        while (pop()){} // 逐个出栈
        reclaim_retired_nodes(); // 回收节点
    }

    std::shared_ptr<T> pop()
    {
        // 1 为每个线程获取风险指针
        HazardPointerOwner hazard_pointer_owner;
        std::atomic<Node*>& hp = hazard_pointer_owner.get_hazard_pointer_for_current_thread();
        Node* old_head = head_.load(std::memory_order_relaxed);
        do
        {
            Node* temp;
            do
            {
                temp = old_head;
                // 2 把当前要访问的old_head设置为本线程的风险指针
                hp.store(old_head, std::memory_order_release);
                // 3 再次load head，校验old_head有没有变
                old_head = head_.load(std::memory_order_acquire);
            } while (temp != old_head);
            // 跳出循环，说明old_head已经被hp保护起来，只要hp不修改，其他线程不会删除它
        } while (old_head && !head_.compare_exchange_weak(old_head, old_head->next_));

        // 4 走到这里说明头节点已经被当前线程摘下，其他线程不会再访问它，因此可以去除保护
        hp.store(nullptr, std::memory_order_release);

        std::shared_ptr<T> res;
        // 再判一次非空
        if (old_head)
        {
            res.swap(old_head->data_);
            // 5 将摘下的头节点放入待回收链表
            RetireListNode* const retire_list_node = new RetireListNode(old_head);
            retire_list_node->next_ = to_be_deleted.load(std::memory_order_relaxed);
            /**
             * std::memory_order_release: 如果 expected = current，则以release的语义执行赋值操作
             * std::memory_order_relaxed: 如果 expected != current，则以release的语义为expected赋值
             * （因为只需要读取最新的值，因此不需要特别严格的语义）
             * 规定后者的严格性不得高于前者
             */
            while (!to_be_deleted.compare_exchange_weak(retire_list_node->next_, retire_list_node,
                std::memory_order_release, std::memory_order_relaxed)){};
            // 6 尝试回收
            reclaim_retired_nodes();
        }
        return res;
    }
};
