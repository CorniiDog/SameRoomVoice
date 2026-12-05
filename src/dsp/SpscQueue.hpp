#pragma once
#include <array>
#include <atomic>
#include <cstddef>
namespace srv {
template<class T,std::size_t N> class SpscQueue {
 static_assert(N>1); std::array<T,N> data_{};
 alignas(64) std::atomic<std::size_t> head_{0}; alignas(64) std::atomic<std::size_t> tail_{0};
public:
 bool push(const T& item) noexcept {auto h=head_.load(std::memory_order_relaxed);auto next=(h+1)%N;if(next==tail_.load(std::memory_order_acquire))return false;data_[h]=item;head_.store(next,std::memory_order_release);return true;}
 bool pop(T& item) noexcept {auto t=tail_.load(std::memory_order_relaxed);if(t==head_.load(std::memory_order_acquire))return false;item=data_[t];tail_.store((t+1)%N,std::memory_order_release);return true;}
};
}
