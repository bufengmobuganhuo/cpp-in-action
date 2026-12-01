//
// Created by zhangyu on 2026/11/3.
//

#pragma once
#include <atomic>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <exception>

class ThreadInterrupted: public std::exception
{
public:
    const char* what() const noexcept override
    {
        return "thread interrupted";
    }
};

class InterruptibleThread
{
private:
    class InterruptFlag
    {
        // 线程是否被请求中断
        std::atomic<bool> flag_;

        std::condition_variable* thread_cond_;

        std::condition_variable_any* thread_cond_any_;

        std::mutex set_clear_mutex_;

    public:
        InterruptFlag(): thread_cond_(nullptr), flag_(false), thread_cond_any_(nullptr)
        {

        }

        void set()
        {
            flag_.store(true, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock_guard(set_clear_mutex_);
            if (thread_cond_)
            {
                thread_cond_->notify_all();
            }
            else if (thread_cond_any_)
            {
                thread_cond_any_->notify_all();
            }
        }

        template<typename Lockable>
        void wait(std::condition_variable_any& cv, Lockable& lk)
        {
            struct CustomLock
            {
                InterruptFlag* self_;
                Lockable& lk_;

                CustomLock(InterruptFlag* self, std::condition_variable_any& cond, Lockable& lk): self_(self), lk_(lk)
                {
                    // 这种也可以加锁，并且这种需要手动释放锁才可以
                    // 这里只需要锁条件变量锁，因为用户锁调用进来时已经锁定了
                    self_->set_clear_mutex_.lock();
                    self_->thread_cond_any_ = &cond;
                }

                /**
                 * cv的wait()的典型实现如下，他要求：
                 * 1. 调用wait前，lock已经锁定
                 * 2. wait内部会先调用lock.unlock()释放锁，然后sleep
                 * 3. 被唤醒后，wait内部会调用lock.lock()重新获取锁
                 * 4. wait返回时，lock处于锁定状态
                 *
                *   template<class Lock>
                    void condition_variable_any::wait(Lock& lock) {
                        unlock_guard guard(lock);          // 内部：lock.unlock()
                        // 睡眠，等待 notify
                        // 醒来后：lock.lock()
                    }
                 */
                void unlock()
                {
                    // 条件变量wait前解锁时，内外部锁都需要解锁
                    lk_.unlock();
                    self_->set_clear_mutex_.unlock();
                }

                void lock()
                {
                    // 条件变量wait完加锁时，内外部锁都需要加锁
                    std::lock(self_->set_clear_mutex_, lk_);
                }

                ~CustomLock()
                {
                    /**
                     * 此处针对两种情况：
                     * 1. wait()正常退出后，用户锁还应该保证持有
                     * 2. wait()抛异常后，异常向上传递，由用户处理用户锁
                     */
                    self_->thread_cond_any_ = nullptr;
                    self_->set_clear_mutex_.unlock();
                }
            };
            CustomLock custom_lock(this, cv, lk);
            interruption_point();
            // 因为此时已经拿到了锁，所以不需要担心竞争问题导致的信号丢失问题，并且wait结束时可以通过CustomLock的析构函数自动释放锁
            cv.wait(custom_lock);
            interruption_point();
        }

        [[nodiscard]] bool is_set() const
        {
            return flag_.load(std::memory_order_relaxed);
        }

        void set_condition_variable(std::condition_variable& cv)
        {
            std::lock_guard<std::mutex> lock_guard(set_clear_mutex_);
            thread_cond_ = &cv;
        }

        void clear_condition_variable()
        {
            std::lock_guard<std::mutex> lock_guard(set_clear_mutex_);
            thread_cond_ = 0;
        }
    };

    inline static thread_local InterruptFlag this_thread_interrupt_flag_;

    std::thread internal_thread_;

    InterruptFlag* flag_;

    static void interruption_point()
    {
        if (this_thread_interrupt_flag_.is_set())
        {
            throw ThreadInterrupted();
        }
    }
public:

    template<typename FunctionType>
    InterruptibleThread(FunctionType f)
    {
        std::promise<InterruptFlag*> promise;
        internal_thread_ = std::thread(
        [f, &promise]
        {
            promise.set_value(&this_thread_interrupt_flag_);
            try
            {
                f();
            }
            catch (const ThreadInterrupted&)
            {

            }
        }
        );
        flag_ = promise.get_future().get();
    }

    void interrupt()
    {
        if (flag_)
        {
            flag_->set();
        }
    }

    /**
     * 调用者的使用方式：
     * std::mutex mutex_;
     * std::condition_variable_any cv;
     *
     * std::unique_lock<std::mutex> lk(mutex_); // 此时已经持有用户锁
     * interruptible_wait(cv, lk);
     *
     */
    template<typename Lockable>
    void interruptible_wait(std::condition_variable_any& cv, Lockable& lock)
    {
        this_thread_interrupt_flag_.wait(cv, lock);
    }
};
