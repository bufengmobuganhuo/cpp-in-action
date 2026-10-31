//
// Created by yuzhang on 2026/10/24.
//

#pragma once
#include <list>
#include <map>
#include <shared_mutex>
#include <utility>
#include <memory>
#include <vector>
#include <mutex>
#include <algorithm>
#include <functional>
#include <stdexcept>

template<typename Key, typename Value, typename Hash=std::hash<Key>>
class ThreadSafeLookupTable
{
private:
    class BucketType // hash表的每个桶，内部类
    {
    private:
        typedef std::pair<Key, Value> BucketValue;
        typedef std::list<BucketValue> BucketData;
        typedef typename BucketData::iterator BucketIterator;
        typedef typename BucketData::const_iterator ConstBucketIterator;

        BucketData bucket_data_;
        mutable std::shared_mutex mutex_;
        BucketIterator find_entry_for(const Key& key);
        ConstBucketIterator find_entry_for(const Key& key) const;
        friend class ThreadSafeLookupTable;
    public:
        Value value_for(const Key& key, const Value& default_value) const; // 从桶获取key对应的value
        void add_or_update_mapping(const Key& key, const Value& value); // 向桶添加键值对
        void remove_mapping(const Key& key); // 从桶中移除Key
    };

    std::vector<std::unique_ptr<BucketType>> buckets_; // 桶列表
    Hash hasher_;
    BucketType& get_bucket(const Key& key) const; // 获取桶
public:
    typedef Key KeyType;
    typedef Value MappingType;
    typedef Hash HashType;

    ThreadSafeLookupTable(unsigned num_buckets = 19, const Hash& hasher = Hash());
    ThreadSafeLookupTable(const ThreadSafeLookupTable&) = delete;
    ThreadSafeLookupTable& operator=(const ThreadSafeLookupTable&) = delete;

    Value value_for(const Key& key, const Value& default_value=Value()) const;
    void add_or_update_mapping(const Key& key, const Value& value);
    void remove_mapping(const Key& key);
    std::map<Key, Value> get_map() const;
};

template <typename Key, typename Value, typename Hash>
typename ThreadSafeLookupTable<Key, Value, Hash>::BucketType::BucketIterator
ThreadSafeLookupTable<Key, Value, Hash>::BucketType::find_entry_for(const Key& key)
{
    return std::find_if(bucket_data_.begin(), bucket_data_.end(),
        [&](const BucketValue& item) { return item.first == key; });
}

template <typename Key, typename Value, typename Hash>
typename ThreadSafeLookupTable<Key, Value, Hash>::BucketType::ConstBucketIterator
ThreadSafeLookupTable<Key, Value, Hash>::BucketType::find_entry_for(const Key& key) const
{
    return std::find_if(bucket_data_.cbegin(), bucket_data_.cend(),
        [&](const BucketValue& item) { return item.first == key; });
}

template <typename Key, typename Value, typename Hash>
Value ThreadSafeLookupTable<Key, Value, Hash>::BucketType::value_for(
    const Key& key, const Value& default_value) const
{
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const ConstBucketIterator found_entry = find_entry_for(key);
    return found_entry == bucket_data_.cend() ? default_value : found_entry->second;
}

template <typename Key, typename Value, typename Hash>
void ThreadSafeLookupTable<Key, Value, Hash>::BucketType::add_or_update_mapping(
    const Key& key, const Value& value)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    const BucketIterator found_entry = find_entry_for(key);
    if (found_entry == bucket_data_.end())
        bucket_data_.emplace_back(key, value);
    else
        found_entry->second = value;
}

template <typename Key, typename Value, typename Hash>
void ThreadSafeLookupTable<Key, Value, Hash>::BucketType::remove_mapping(const Key& key)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    const BucketIterator found_entry = find_entry_for(key);
    if (found_entry != bucket_data_.end())
        bucket_data_.erase(found_entry);
}

template <typename Key, typename Value, typename Hash>
typename ThreadSafeLookupTable<Key, Value, Hash>::BucketType&
ThreadSafeLookupTable<Key, Value, Hash>::get_bucket(const Key& key) const
{
    const std::size_t bucket_index = hasher_(key) % buckets_.size();
    return *buckets_[bucket_index];
}

template <typename Key, typename Value, typename Hash>
ThreadSafeLookupTable<Key, Value, Hash>::ThreadSafeLookupTable(
    unsigned num_buckets, const Hash& hasher)
    : buckets_(num_buckets), hasher_(hasher)
{
    if (num_buckets == 0)
        throw std::invalid_argument("num_buckets must be greater than 0");

    for (auto& bucket : buckets_)
        bucket = std::make_unique<BucketType>();
}

template <typename Key, typename Value, typename Hash>
Value ThreadSafeLookupTable<Key, Value, Hash>::value_for(
    const Key& key, const Value& default_value) const
{
    return get_bucket(key).value_for(key, default_value);
}

template <typename Key, typename Value, typename Hash>
void ThreadSafeLookupTable<Key, Value, Hash>::add_or_update_mapping(
    const Key& key, const Value& value)
{
    get_bucket(key).add_or_update_mapping(key, value);
}

template <typename Key, typename Value, typename Hash>
void ThreadSafeLookupTable<Key, Value, Hash>::remove_mapping(const Key& key)
{
    get_bucket(key).remove_mapping(key);
}

template <typename Key, typename Value, typename Hash>
std::map<Key, Value> ThreadSafeLookupTable<Key, Value, Hash>::get_map() const
{
    std::vector<std::shared_lock<std::shared_mutex>> locks;
    locks.reserve(buckets_.size());
    for (const auto& bucket : buckets_)
        locks.emplace_back(bucket->mutex_);

    std::map<Key, Value> result;
    for (const auto& bucket : buckets_)
        for (const typename BucketType::BucketValue& entry : bucket->bucket_data_)
            result.insert(entry);
    return result;
}
