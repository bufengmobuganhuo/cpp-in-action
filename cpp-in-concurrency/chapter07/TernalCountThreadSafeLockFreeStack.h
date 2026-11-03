//
// Created by yuzhang on 2026/10/26.
//

#pragma once
#include <atomic>
#include <memory>

template<typename T>
class TernalCountThreadSafeLockFreeStack
{
private:
    struct Node;
    struct CountedNodePtr
    {
        int external_cnt_;
        // 当前节点的ptr
        Node* cur_node_ptr_;
    };
    struct Node
    {
        std::shared_ptr<T> data_;
        std::atomic<int> internal_cnt;
        CountedNodePtr next;

        Node(const T& value): data_(std::make_shared<T>(value)), internal_cnt(0){}
    };

    std::atomic<CountedNodePtr> head_;

public:
    void push(const T& data)
    {
        CountedNodePtr counted_node;
        counted_node.cur_node_ptr_ = new Node(data);
        // 可以看出来，external_cnt是当前节点作为头节点时的引用计数
        counted_node.external_cnt_ = 1;
        // 更新头节点
        while (!head_.compare_exchange_weak(counted_node.cur_node_ptr_->next, counted_node));
    }

    ~TernalCountThreadSafeLockFreeStack()
    {
        while (pop()){}
    }

    std::shared_ptr<T> pop()
    {
        CountedNodePtr old_head = head_.load();

        for (;;)
        {
            CountedNodePtr new_counter;
            do
            {
                new_counter = old_head;
                // 1 有新的线程访问head，所以为head的外部指针+1
                ++new_counter.external_cnt_;
            }
            // 双重检查的作用和保护指针的实现一样，防止其他线程在new_counter = old_head之后修改并释放了这个head
            while (!head_.compare_exchange_strong(old_head, new_counter));
            // 把+1过的external_cnt_赋值给old_head以供后面使用
            old_head.external_cnt_ = new_counter.external_cnt_;

            // 截止到目前，这个old_head被保护起来，可以保证不会有其他线程把他清理掉，所以如果这个old_head的ptr不存在，那说明真的不存在
            Node* const cur_node_ptr = old_head.cur_node_ptr_;
            if (!cur_node_ptr)
            {
                return std::shared_ptr<T>();
            }

            // 尝试将头节点摘下来
            if (head_.compare_exchange_strong(old_head, cur_node_ptr->next))
            {
                std::shared_ptr<T> res;
                // 只有一个线程可以将头节点摘下来，因此这里可以直接交换值
                res.swap(cur_node_ptr->data_);
                // 头节点被摘下来了，所以要更新external_cnt
                // -1：当前线程刚刚的+1操作；-1：已经不是头节点了，所以减去push时的+1
                int const count_increase = old_head.external_cnt_ - 2;

                // 1. internal_cnt + count_increase：因为此时old_head被摘下来了，已经不是头节点了，
                // 那其他线程也无法通过external_count来保护这个节点，因此需要将已经拿到这个节点的访问权的线程
                // （也可能是本线程在上面的do-while中加了多次）引用转移到internal_cnt
                if (cur_node_ptr->internal_cnt.fetch_add(count_increase) == -count_increase)
                {
                    // fetch_add返回的是add之前的值，那就是说 internal_cnt(原来的internal_cnt，是负数) + count_increase(新external_cnt) = 0
                    // internal_cnt是负数说明那些没摘下头节点的线程执行了internal_cnt.fetch_sub，
                    // 并且他们执行完的数量和他们之前为external_cnt增加的计数相等，说明其他线程已经结束了，那当前线程就可以删除该节点
                    delete cur_node_ptr;
                }
                return res;
            }
            // 当前线程没有成功摘下节点，那就要将刚才do-while中对old_head的external_cnt - 1
            // 走到这里说明old_head被其他线程摘下去了，所以只能为internal_cnt - 1
            // 但是由于这里-1的时候，可能那个摘下头节点的线程还没来得及执行“internal_cnt.fetch_add”，所以internal_cnt可能是负数
            else if (cur_node_ptr->internal_cnt.fetch_sub(1) == 1)
            {
                // fetch_sub返回的是sub之前的值，通过internal_cnt = 1，可以得到如下结论：
                // 1. 节点已经被其他线程摘下
                // 2. 不会再有其他线程获取该节点的新引用
                // 同时我们还可以有这个推论：由于只能有一个线程摘下头节点，那么internal_cnt.fetch_add只会执行一次。
                // 而在这个fetch_add执行之前，其他线程执行的都是fetch_sub，那么internal_cnt只能是负数，但是这里internal_cnt = 1 > 0，
                // 说明fetch_add已经执行过了，那也就是说res.swap(cur_node_ptr->data_)执行过了，不会再有其他线程访问data了，所以删除是安全的
                // 这里之所以会出现1，是有如下case：
                // T1时刻假定线程A和B对external_cnt加了2次，此时external_cnt = 3, internal_cnt = 0
                // T2时刻，线程A摘下了节点，并且为internal_cnt + external_cnt - 2 = 1
                // T3时刻，线程B运行到这里，所以删除，并且internal_cnt = 1
                delete cur_node_ptr;
            }
        }
    }
};
