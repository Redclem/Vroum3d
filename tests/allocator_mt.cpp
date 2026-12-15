#include "../vroum3d/vroum3d.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

using namespace Vroum3d;
using namespace Vroum3d::Core;

int main(int, char*[])
{
  Instance inst;

  VkPhysicalDeviceMemoryProperties mem_props{};
  vkGetPhysicalDeviceMemoryProperties(inst.pdev(), &mem_props);

  std::vector<uint32_t> host_mem_types;
  std::vector<uint32_t> all_mem_types;
  for(uint32_t i = 0; i < mem_props.memoryTypeCount; ++i)
  {
    all_mem_types.push_back(i);
    if(mem_props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
      host_mem_types.push_back(i);
  }
  check(!all_mem_types.empty());

  constexpr std::size_t n_threads = 4;
  constexpr std::size_t n_iters = 500;

  // Phase 1: concurrent allocate + map/write/unmap + free across threads & memory types
  {
    std::vector<std::vector<Allocator::owned_memory_t>> handoff(n_threads);
    std::vector<std::thread> threads;
    threads.reserve(n_threads);

    for(std::size_t t = 0; t < n_threads; ++t)
    {
      threads.emplace_back([&, t]() {
        std::mt19937_64 rng(0x12345678ULL + t * 997ULL);
        std::uniform_int_distribution<std::size_t> size_dist(64, 65536);
        std::uniform_int_distribution<std::size_t> align_shift_dist(0, 8);

        std::vector<Allocator::owned_memory_t> local_blocks;
        const uint32_t mem_idx = !host_mem_types.empty() ? host_mem_types[t % host_mem_types.size()] : all_mem_types[t % all_mem_types.size()];

        for(std::size_t i = 0; i < n_iters; ++i)
        {
          const VkDeviceSize sz = size_dist(rng);
          const VkDeviceSize align = 1ULL << align_shift_dist(rng);
          Allocator::owned_memory_t blk = inst.allocate(mem_idx, sz, align);
          check(blk.offset() % align == 0);
          check(blk.size() >= sz);

          if(blk.visible())
          {
            char* ptr = inst.map(blk);
            const uint32_t tag = uint32_t((t << 20) | i);
            std::memcpy(ptr, &tag, sizeof(tag));
            inst.flush(blk);
            inst.unmap(blk);
          }

          if((i % 3) == 0 && !local_blocks.empty())
          {
            inst.free(local_blocks.back());
            local_blocks.pop_back();
          }

          if((i % 5) == 0)
            handoff[t].push_back(std::move(blk));
          else
            local_blocks.push_back(std::move(blk));
        }

        for(auto &b: local_blocks)
          inst.free(b);
      });
    }

    for(auto &th: threads)
      th.join();

    // Cross-thread free: thread (t + 1) frees thread t's handoff blocks
    threads.clear();
    for(std::size_t t = 0; t < n_threads; ++t)
    {
      threads.emplace_back([&, t]() {
        const std::size_t src = (t + 1) % n_threads;
        for(auto &b: handoff[src])
          inst.free(b);
      });
    }
    for(auto &th: threads)
      th.join();

    inst.collect();
  }

  // Phase 2: concurrent allocation on a single memory type + overlap verification
  {
    const uint32_t shared_mem_idx = all_mem_types[0];
    std::vector<std::vector<Allocator::owned_memory_t>> per_thread_blocks(n_threads);
    std::vector<std::thread> threads;

    for(std::size_t t = 0; t < n_threads; ++t)
    {
      threads.emplace_back([&, t]() {
        std::mt19937_64 rng(0xCAFEBABEULL + t * 131ULL);
        std::uniform_int_distribution<std::size_t> size_dist(32, 32768);
        for(std::size_t i = 0; i < 200; ++i)
        {
          per_thread_blocks[t].push_back(inst.allocate(shared_mem_idx, size_dist(rng), 64));
        }
      });
    }
    for(auto &th: threads)
      th.join();

    struct Range
    {
      Allocator::mem_handle_t mem;
      VkDeviceSize begin;
      VkDeviceSize end;
    };
    std::vector<Range> ranges;
    for(const auto &vec: per_thread_blocks)
      for(const auto &b: vec)
        ranges.push_back({b.memory(), b.offset(), b.offset() + b.size()});

    std::sort(ranges.begin(), ranges.end(), [](const Range &a, const Range &b) {
      if(a.mem != b.mem)
        return a.mem < b.mem;
      return a.begin < b.begin;
    });

    for(std::size_t i = 1; i < ranges.size(); ++i)
    {
      if(ranges[i - 1].mem == ranges[i].mem)
        check(ranges[i - 1].end <= ranges[i].begin);
    }

    for(auto &vec: per_thread_blocks)
      for(auto &b: vec)
        inst.free(b);

    inst.collect();
  }

  return 0;
}
