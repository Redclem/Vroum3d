#include "allocator.h"

#include "../testing.h"
#include "../volk_wrapper.h"

#include <cassert>
#include <filesystem>
#include <stdexcept>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Core
{

void Allocator::init(VkDevice dev, VkPhysicalDevice pdev)
{
  m_device = dev;

  vkGetPhysicalDeviceMemoryProperties(pdev, &m_mem_props);

  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(pdev, &props);

  m_nonCoherentAtomSize = props.limits.nonCoherentAtomSize;
}

Allocator::device_block_ptr_t Allocator::allocate_device_block(std::uint32_t idx, VkDeviceSize size, void* pnext)
{
  auto &pool = m_pools[idx];

  union mh_t
  {
    VkDeviceMemory dm;
    device_block_ptr_t mh = nullptr;

    operator VkDeviceMemory() const { return dm; }

    operator std::uint64_t() const { return mh; }
  } mh;

  auto device_block = pool.device_blocks.allocate();

  if constexpr(!c_dry_allocation)
  {
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, pnext, size, idx};

    VkMemoryAllocateFlagsInfoKHR fi;

    if(m_enable_device_address)
    {
      fi = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT_KHR, 0};

      mai.pNext = &fi;
    }

    vk_check(vkAllocateMemory(m_device, &mai, nullptr, &mh.dm));
  }
  else
    mh.mh = device_block;

  device_block->mem_handle = mh;
  device_block->idx = idx;
  device_block->visible = m_mem_props.memoryTypes[idx].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  device_block->coherent = m_mem_props.memoryTypes[idx].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

  if(pool.first_device_block)
    pool.first_device_block->prev = device_block;

  device_block->next = pool.first_device_block;
  pool.first_device_block = device_block;

  return device_block;
}

Allocator::block_ptr_t Allocator::allocate_fresh_block(std::uint32_t idx)
{
  auto &pool = m_pools[idx];
  auto device_block = allocate_device_block(idx);

  block_ptr_t new_block = pool.bag.allocate();

  new_block->size = c_largest_block_size;
  new_block->offset = 0;
  new_block->mem_handle = device_block->mem_handle;
  new_block->mem_idx = idx;
  new_block->device_memory_block = device_block;

  return new_block;
}

void Allocator::destroy()
{
  for(std::uint32_t idx = 0; idx < c_n_mem_types; ++idx)
  {
    auto &pool = m_pools[idx];
    std::lock_guard<std::mutex> lock(pool.alloc_mutex);
    drain_deferred_frees_locked(idx);

    if constexpr(!c_dry_allocation)
    {
      if constexpr(c_testing)
      {
        if(pool.first_device_block)
          throw std::runtime_error("Allocator has allocated device blocks at destruction");
      }

      for(device_block_ptr_t b(pool.first_device_block); b;)
      {
        vkFreeMemory(m_device, b->mem_handle, nullptr);
        auto tmp = b->next;
        pool.device_blocks.release(b);
        b = tmp;
      }
      pool.first_device_block = nullptr;
    }
  }
}

void Allocator::insert_block(std::uint32_t mem_idx, block_ptr_t block, PrimaryBin::addr_t addr)
{
  assert(block->size + block->offset <= c_largest_block_size);

  auto &bin = m_pools[mem_idx].prim_bin;
  block_ptr_t &oldblock = bin.head_ptr_at(addr);

  assert(!oldblock || oldblock->list_prev == nullptr);

  if(oldblock)
  {
    oldblock->list_prev = block;

    assert(oldblock->size + oldblock->offset <= c_largest_block_size);
    assert(!oldblock || bin.addr(oldblock->size) == addr);
  }
  else // Set free flag
    bin.set_free_flag(addr);

  block->list_prev = nullptr;
  block->list_next = oldblock;
  block->free = true;
  oldblock = block;

  assert(!oldblock || oldblock->list_prev == nullptr);
}

Allocator::block_ptr_t Allocator::get_block(std::uint32_t mem_idx, VkDeviceSize size)
{
  auto &bin = m_pools[mem_idx].prim_bin;
  auto [idx_prim, idx_sec] = bin.addr(size);

  // Increment bin
  if(idx_sec == c_sec_bin_size - 1)
  {
    idx_prim++;

    if(idx_prim == c_prim_bin_size)
      return allocate_fresh_block(mem_idx);

    idx_sec = 0;
  }
  else
  {
    idx_sec++;
  }

  // Find non empty bin

  if(!(bin.free & (1ull << idx_prim))              // No right sec bin
     || !(bin.sec_bins[idx_prim].free >> idx_sec)) // Or no right list in sec bin
  {
    idx_sec = 0; // Reset search for secondary block.

    auto free_shift = (bin.free >> idx_prim) & ~1ull;

    if(free_shift == 0) // No more blocks !
    {
      return allocate_fresh_block(mem_idx);
    }

    idx_prim = idx_prim + fsb(free_shift);
  }

  auto &secbin = bin.sec_bins[idx_prim];
  assert(secbin.free >> idx_sec);

  idx_sec += fsb(secbin.free >> idx_sec);

  // Found the list head!
  auto &head = secbin.list_heads[idx_sec];
  block_ptr_t block = head;

  if(auto ln = head->list_next; ln)
  {
    ln->list_prev = nullptr;
    head = ln;
  }
  else
  {
    bin.unset_free_flag({idx_prim, idx_sec});
    head = nullptr;
  }

  // Manage free flags

  block->free = false;
  assert(block->size >= size);
  return block;
}

Allocator::block_ptr_t Allocator::allocate_inner(std::uint32_t mem_idx, VkDeviceSize size, VkDeviceSize alignment)
{
  if(size > c_largest_block_size)
    throw std::runtime_error("Allocation of GPU memory block larger than maximum block size");

  auto &pool = m_pools[mem_idx];
  std::lock_guard<std::mutex> lock(pool.alloc_mutex);
  if(pool.deferred_free_head.load(std::memory_order_relaxed) != nullptr)
    drain_deferred_frees_locked(mem_idx);

  auto block = get_block(mem_idx, size + alignment - 1);

  // Align
  if(auto aligndef = block->offset % alignment; aligndef)
  {
    auto added_bytes = alignment - aligndef;
    // There must be a physical previous block

    auto pb = block->phys_prev;
    if(pb->free) // Enlarge previous free block
    {
      auto init_addr = PrimaryBin::addr(pb->size);
      auto new_size = pb->size + added_bytes;

      auto new_addr = PrimaryBin::addr(pb->size);

      if(new_addr != init_addr)
      {
        remove_free_list(pb);
        pb->size = new_size;
        insert_block(mem_idx, pb, new_addr);
      }
      else
      {
        pb->size = new_size;
      }

      assert(pb->size + pb->offset <= c_largest_block_size);
    }
    else
    { // Create new free block
      auto nb = m_pools[mem_idx].bag.allocate();
      nb->size = added_bytes;
      nb->offset = block->offset;
      nb->mem_handle = block->mem_handle;
      nb->device_memory_block = block->device_memory_block;
      nb->mem_idx = block->mem_idx;

      // 4 pts to change in phys list
      nb->phys_next = block;
      nb->phys_prev = block->phys_prev;
      nb->phys_prev->phys_next = nb;
      block->phys_prev = nb;

      assert(nb->size + nb->offset <= c_largest_block_size);

      insert_block(mem_idx, nb);
    }
    block->offset += added_bytes;
    block->size -= added_bytes;
  }

  if(block->size != size) // Larger block. Split
  {
    auto residual = split_block(size, block);
    insert_block(mem_idx, residual);
  }

  assert(block->size + block->offset <= c_largest_block_size);

  return block;
}

Allocator::block_ptr_t Allocator::split_block(VkDeviceSize size, block_ptr_t block)
{
  assert(block->size >= size);
  block_ptr_t remain_block = m_pools[block->mem_idx].bag.allocate();

  remain_block->size = block->size - size;
  remain_block->mem_handle = block->mem_handle;
  remain_block->device_memory_block = block->device_memory_block;
  remain_block->offset = block->offset + size;
  remain_block->mem_idx = block->mem_idx;

  block->size = size;

  // Edit the 4 pointers in the linked list
  remain_block->phys_next = block->phys_next;
  if(block->phys_next)
    remain_block->phys_next->phys_prev = remain_block;

  remain_block->phys_prev = block;
  block->phys_next = remain_block;

  assert(block->size + block->offset <= c_largest_block_size);
  assert(remain_block->size + remain_block->offset <= c_largest_block_size);

  assert(block->size + remain_block->size <= c_largest_block_size);

  return remain_block;
}

Allocator::block_ptr_t Allocator::merge_insert(block_ptr_t b)
{
  if(auto next_block = b->phys_next; next_block && next_block->free)
  {
    assert(next_block->mem_handle == b->mem_handle);
    assert(next_block->device_memory_block == b->device_memory_block);
    assert(b->size + next_block->size <= c_largest_block_size);

    remove_free_list(next_block);

    // Update physical list
    if(next_block->phys_next)
      next_block->phys_next->phys_prev = b;

    b->phys_next = next_block->phys_next;

    // Adjust block size
    b->size += next_block->size;

    m_pools[b->mem_idx].bag.release(next_block);
  }

  if(auto prev_block = b->phys_prev; prev_block && prev_block->free)
  {
    assert(prev_block->mem_handle == b->mem_handle);
    assert(b->size + prev_block->size <= c_largest_block_size);

    // Update phyiscal list
    prev_block->phys_next = b->phys_next;

    if(b->phys_next)
      b->phys_next->phys_prev = prev_block;

    remove_free_list(prev_block);

    // Adjust block size and offset
    prev_block->size += b->size;

    m_pools[b->mem_idx].bag.release(b);

    b = prev_block;
  }

  return b;
}

void Allocator::remove_free_list(block_ptr_t removed)
{
  // Remove from the free list; either it has a previous block in free list or not
  if(!removed->list_prev) // Find it ourselves
  {
    auto &prim_bin = m_pools[removed->mem_idx].prim_bin;
    auto addr = prim_bin.addr(removed->size);
    auto &list_head = prim_bin.head_ptr_at(addr); // List head is this block
    assert(list_head == removed);

    if(auto lhn = list_head->list_next; lhn)
    {
      assert(lhn->size + lhn->offset <= c_largest_block_size);

      lhn->list_prev = nullptr;
      list_head = lhn;
    }
    else
    {
      list_head = nullptr;
      prim_bin.unset_free_flag(addr);
    }
  }
  else
  {
    // Edit 2 pointers for linked list remove; do not care for ptr of remove block
    // Previous block exists and list is not empty
    if(removed->list_next)
      removed->list_next->list_prev = removed->list_prev;

    removed->list_prev->list_next = removed->list_next;
  }
}

void Allocator::free_immediate_locked(block_ptr_t b)
{
  if(b->dedicated)
  {
    free_dedicated_locked(b);
    return;
  }

  b = merge_insert(b);

  if(b->size == c_largest_block_size)
  {
    auto &pool = m_pools[b->mem_idx];
    free_device_block(b->device_memory_block);
    pool.bag.release(b);
  }
  else
    insert_block(b->mem_idx, b);
}

void Allocator::drain_deferred_frees_locked(std::uint32_t mem_idx)
{
  auto &pool = m_pools[mem_idx];
  void* head_raw = pool.deferred_free_head.exchange(nullptr, std::memory_order_acquire);
  if(!head_raw)
    return;

  std::uint32_t drained_count = 0;
  VkDeviceSize drained_bytes = 0;

  block_ptr_t cur = block_bag_t::from_raw(head_raw);
  while(cur)
  {
    block_ptr_t next = cur->list_next;
    cur->list_next = nullptr;
    drained_count++;
    drained_bytes += cur->size;
    free_immediate_locked(cur);
    cur = next;
  }

  pool.deferred_free_count.fetch_sub(drained_count, std::memory_order_relaxed);
  pool.deferred_free_bytes.fetch_sub(drained_bytes, std::memory_order_relaxed);
}

void Allocator::free(block_ptr_t b)
{
  auto &pool = m_pools[b->mem_idx];
  const VkDeviceSize b_size = b->size;

  void* expected = pool.deferred_free_head.load(std::memory_order_relaxed);
  do
  {
    b->list_next = block_bag_t::from_raw(expected);
  } while(!pool.deferred_free_head.compare_exchange_weak(expected, b.raw(), std::memory_order_release, std::memory_order_relaxed));

  const auto count = pool.deferred_free_count.fetch_add(1, std::memory_order_relaxed) + 1;
  const auto bytes = pool.deferred_free_bytes.fetch_add(b_size, std::memory_order_relaxed) + b_size;

  if(count >= c_deferred_drain_count || bytes >= c_deferred_drain_bytes)
  {
    std::unique_lock<std::mutex> lock(pool.alloc_mutex, std::try_to_lock);
    if(lock.owns_lock())
      drain_deferred_frees_locked(b->mem_idx);
  }
}

void Allocator::collect()
{
  for(std::uint32_t idx = 0; idx < c_n_mem_types; ++idx)
  {
    auto &pool = m_pools[idx];
    if(pool.deferred_free_head.load(std::memory_order_relaxed) == nullptr)
      continue;
    std::unique_lock<std::mutex> lock(pool.alloc_mutex, std::try_to_lock);
    if(lock.owns_lock())
      drain_deferred_frees_locked(idx);
  }
}

void Allocator::free_device_block(device_block_ptr_t block)
{
  auto &pool = m_pools[block->idx];
  if(block == pool.first_device_block)
    pool.first_device_block = block->next;
  else
    block->prev->next = block->next;

  if(block->next)
    block->next->prev = block->prev;

  if constexpr(!c_dry_allocation)
    vkFreeMemory(m_device, block->mem_handle, nullptr);
  pool.device_blocks.release(block);
}

char* Allocator::map(block_ptr_t block)
{
  auto dev_block = block->device_memory_block;
  std::lock_guard<std::mutex> lock(dev_block->map_mutex);
  if(dev_block->mapped_addr)
  {
    dev_block->n_mapped++;
  }
  else
  {
    vk_check(vkMapMemory(m_device, dev_block->mem_handle, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&dev_block->mapped_addr)));
    dev_block->n_mapped = 1;
  }

  return dev_block->mapped_addr + block->offset;
}

void Allocator::unmap(block_ptr_t block)
{
  auto dev_block = block->device_memory_block;
  std::lock_guard<std::mutex> lock(dev_block->map_mutex);

  if(dev_block->n_mapped == 1)
  {
    vkUnmapMemory(m_device, dev_block->mem_handle);
    dev_block->mapped_addr = nullptr;
    dev_block->n_mapped = 0;
  }
  else
    dev_block->n_mapped--;
}

void Allocator::flush_inner(block_ptr_t block)
{
  flush_range_inner(block, 0, block->size);
}

void Allocator::flush_range_inner(block_ptr_t block, VkDeviceSize offset, VkDeviceSize size)
{
  offset = std::min(offset, block->size);
  size = std::min(size, block->size - offset);
  if(size == 0)
    return;

  auto atom_mask = m_nonCoherentAtomSize - 1;
  auto inv_atom_mask = ~atom_mask;

  VkDeviceSize abs_ofs = block->offset + offset;
  VkDeviceSize flush_ofs = abs_ofs & inv_atom_mask;
  VkDeviceSize flush_end = (abs_ofs + size + atom_mask) & inv_atom_mask;
  VkDeviceSize flush_len = flush_end - flush_ofs;

  VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, block->mem_handle, flush_ofs, flush_len};

  vk_check(vkFlushMappedMemoryRanges(m_device, 1, &mr));
}

void Allocator::invalidate_inner(block_ptr_t block)
{
  invalidate_range_inner(block, 0, block->size);
}

void Allocator::invalidate_range_inner(block_ptr_t block, VkDeviceSize offset, VkDeviceSize size)
{
  offset = std::min(offset, block->size);
  size = std::min(size, block->size - offset);
  if(size == 0)
    return;

  auto atom_mask = m_nonCoherentAtomSize - 1;
  auto inv_atom_mask = ~atom_mask;

  VkDeviceSize abs_ofs = block->offset + offset;
  VkDeviceSize invalidate_ofs = abs_ofs & inv_atom_mask;
  VkDeviceSize invalidate_end = (abs_ofs + size + atom_mask) & inv_atom_mask;
  VkDeviceSize invalidate_len = invalidate_end - invalidate_ofs;

  VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, block->mem_handle, invalidate_ofs, invalidate_len};

  vk_check(vkInvalidateMappedMemoryRanges(m_device, 1, &mr));
}

Allocator::allocated_memory_t Allocator::allocate_dedicated(uint32_t mem_idx, VkDeviceSize s, void* pnext)
{
  auto &pool = m_pools[mem_idx];
  std::lock_guard<std::mutex> lock(pool.alloc_mutex);
  if(pool.deferred_free_head.load(std::memory_order_relaxed) != nullptr)
    drain_deferred_frees_locked(mem_idx);

  auto dev_block = allocate_device_block(mem_idx, s, pnext);

  auto block = pool.bag.allocate();

  block->size = s;
  block->offset = 0;
  block->mem_idx = mem_idx;
  block->free = false;
  block->dedicated = true;
  block->mem_handle = dev_block->mem_handle;
  block->device_memory_block = dev_block;

  return block;
}

void Allocator::free_dedicated_locked(block_ptr_t b)
{
  auto &pool = m_pools[b->mem_idx];
  free_device_block(b->device_memory_block);
  pool.bag.release(b);
}

} // namespace Vroum3d::Core
