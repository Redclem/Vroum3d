#include "../vroum3d/vroum3d.h"

#include <chrono>
#include <iostream>
#include <random>
#include <thread>
#include <vector>

using namespace Vroum3d;
using namespace Vroum3d::Core;

namespace
{

struct BenchResult
{
  double total_ms = 0.0;
  double alloc_ns = 0.0;
  double free_ns = 0.0;
};

BenchResult run_single_thread(Instance &inst, const std::vector<uint32_t> &mem_types, std::size_t total_blocks)
{
  std::vector<Allocator::owned_memory_t> blocks;
  blocks.reserve(total_blocks);

  std::mt19937_64 rng(42);
  std::uniform_int_distribution<std::size_t> size_dist(64, 65536);
  std::uniform_int_distribution<int> align_dist(4, 8);

  const auto t0 = std::chrono::high_resolution_clock::now();
  for(std::size_t i = 0; i < total_blocks; ++i)
  {
    const uint32_t mem_idx = mem_types[i % mem_types.size()];
    blocks.push_back(inst.allocate(mem_idx, size_dist(rng), 1ULL << align_dist(rng)));
  }
  const auto t1 = std::chrono::high_resolution_clock::now();

  for(auto &b: blocks)
    inst.free(b);
  inst.collect();
  const auto t2 = std::chrono::high_resolution_clock::now();

  const double alloc_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / double(total_blocks);
  const double free_ns = std::chrono::duration<double, std::nano>(t2 - t1).count() / double(total_blocks);
  const double total_ms = std::chrono::duration<double, std::milli>(t2 - t0).count();
  return {total_ms, alloc_ns, free_ns};
}

BenchResult run_multi_thread(Instance &inst, const std::vector<uint32_t> &mem_types, std::size_t total_blocks, std::size_t n_threads)
{
  const std::size_t per_thread = total_blocks / n_threads;
  std::vector<std::vector<Allocator::owned_memory_t>> thread_blocks(n_threads);
  for(auto &v: thread_blocks)
    v.reserve(per_thread);

  const auto t0 = std::chrono::high_resolution_clock::now();
  {
    std::vector<std::thread> threads;
    threads.reserve(n_threads);
    for(std::size_t t = 0; t < n_threads; ++t)
    {
      threads.emplace_back([&, t]() {
        std::mt19937_64 rng(42 + t);
        std::uniform_int_distribution<std::size_t> size_dist(64, 65536);
        std::uniform_int_distribution<int> align_dist(4, 8);
        const uint32_t mem_idx = mem_types[t % mem_types.size()];

        for(std::size_t i = 0; i < per_thread; ++i)
          thread_blocks[t].push_back(inst.allocate(mem_idx, size_dist(rng), 1ULL << align_dist(rng)));
      });
    }
    for(auto &th: threads)
      th.join();
  }
  const auto t1 = std::chrono::high_resolution_clock::now();

  {
    std::vector<std::thread> threads;
    threads.reserve(n_threads);
    for(std::size_t t = 0; t < n_threads; ++t)
    {
      threads.emplace_back([&, t]() {
        for(auto &b: thread_blocks[t])
          inst.free(b);
      });
    }
    for(auto &th: threads)
      th.join();
  }
  inst.collect();
  const auto t2 = std::chrono::high_resolution_clock::now();

  const double actual_blocks = double(per_thread * n_threads);
  const double alloc_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / actual_blocks;
  const double free_ns = std::chrono::duration<double, std::nano>(t2 - t1).count() / actual_blocks;
  const double total_ms = std::chrono::duration<double, std::milli>(t2 - t0).count();
  return {total_ms, alloc_ns, free_ns};
}

} // namespace

int main(int, char*[])
{
  Instance inst;

  VkPhysicalDeviceMemoryProperties mem_props{};
  vkGetPhysicalDeviceMemoryProperties(inst.pdev(), &mem_props);

  std::vector<uint32_t> distinct_mem_types;
  for(uint32_t i = 0; i < mem_props.memoryTypeCount && distinct_mem_types.size() < 4; ++i)
    distinct_mem_types.push_back(i);

  constexpr std::size_t total_blocks = 100000;
  const std::size_t n_threads = std::min<std::size_t>(4, std::max<std::size_t>(2, std::thread::hardware_concurrency()));

  auto st = run_single_thread(inst, {distinct_mem_types[0]}, total_blocks);
  auto mt_same = run_multi_thread(inst, {distinct_mem_types[0]}, total_blocks, n_threads);
  auto mt_sharded = run_multi_thread(inst, distinct_mem_types, total_blocks, n_threads);

  std::cout << "Benchmark (" << total_blocks << " blocks, " << n_threads << " threads):\n";
  std::cout << "  Single-thread (1 mem_idx)      : " << st.total_ms << " ms | alloc " << st.alloc_ns << " ns | free+collect " << st.free_ns << " ns\n";
  std::cout << "  Multi-thread  (shared mem_idx) : " << mt_same.total_ms << " ms | alloc " << mt_same.alloc_ns << " ns | free+collect " << mt_same.free_ns
            << " ns\n";
  std::cout << "  Multi-thread  (sharded mem_idx): " << mt_sharded.total_ms << " ms | alloc " << mt_sharded.alloc_ns << " ns | free+collect "
            << mt_sharded.free_ns << " ns (speedup: " << (st.total_ms / mt_sharded.total_ms) << "x)\n";

  return 0;
}
