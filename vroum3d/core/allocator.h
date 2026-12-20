#ifndef VROUM3D_CORE_ALLOCATOR_H_INCLUDED
#define VROUM3D_CORE_ALLOCATOR_H_INCLUDED

#include "../bag.hpp"
#include "../volk_wrapper.h"
#include "vkutil.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <malloc.h>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#include <vulkan/vulkan_core.h>

namespace Vroum3d::Core
{

class Allocator : public NonCopyable {
public:
#ifdef VROUM3D_ALLOCATOR_DRY_ALLOC
  static constexpr bool c_dry_allocation = true;
#else
  static constexpr bool c_dry_allocation = false;
#endif

  using mem_handle_t = std::conditional_t<c_dry_allocation, std::uint64_t, VkDeviceMemory>;

  static std::uint32_t int_log2(VkDeviceSize x)
  {
    std::uint32_t log(0);
    if(x >= (1ull << 32)) log |= 32, x >>= 32;
    if(x >= (1ull << 16)) log |= 16ull, x >>= 16;
    if(x >= (1ull << 8)) log |= 8, x >>= 8;
    if(x >= (1ull << 4)) log |= 4, x >>= 4;
    if(x >= (1ull << 2)) log |= 2, x >>= 2;
    if(x >= (1ull << 1)) log |= 1ull, x >>= 1;

    return log;
  }

  static std::uint32_t fsb(uint64_t a)
  {
    int l(0);
    if((a & 0xFFFFFFFF) == 0) l |= 32, a >>= 32;
    if((a & 0xFFFF) == 0) l |= 16, a >>= 16;
    if((a & 0xFF) == 0) l |= 8, a >>= 8;
    if((a & 0xF) == 0) l |= 4, a >>= 4;
    if((a & 0x3) == 0) l |= 2, a >>= 2;
    if((a & 0x1) == 0) l |= 1, a >>= 1;
    return l;
  }

  using bit_field_t = std::uint32_t;
  static constexpr std::size_t c_log_largest_block_size = 28, c_log_smallest_block_size = 5;
  static constexpr std::size_t c_largest_block_size = 1 << c_log_largest_block_size, c_smallest_block_size = 1 << c_log_smallest_block_size;

  static constexpr std::size_t c_prim_bin_size = c_log_largest_block_size - c_log_smallest_block_size + 1;
  static constexpr std::size_t c_sec_bin_size = 16;

  static constexpr std::size_t c_n_mem_types = VK_MAX_MEMORY_TYPES;

  static constexpr std::size_t c_mem_idx_bit_width = 8;

  static constexpr std::uint32_t c_deferred_drain_count = 64;
  static constexpr VkDeviceSize c_deferred_drain_bytes = c_largest_block_size / 4; // 64 MiB

  static_assert(c_n_mem_types <= (1 << c_mem_idx_bit_width));

private:
  VkDevice m_device = VK_NULL_HANDLE;
  VkPhysicalDeviceMemoryProperties m_mem_props;
  VkDeviceSize m_nonCoherentAtomSize;

  struct DeviceBlock;
  using device_blocks_t = Bag<DeviceBlock, 256>;
  using device_block_ptr_t = device_blocks_t::ptr_t;

  struct DeviceBlock
  {
    VkDeviceMemory mem_handle;
    char* mapped_addr = nullptr;
    std::uint32_t idx : c_mem_idx_bit_width;
    device_block_ptr_t prev, next;
    bool visible : 1, coherent : 1;
    std::uint32_t n_mapped = 0;
    std::mutex map_mutex;
  };

  struct MemBlock;

  using block_bag_t = Bag<MemBlock>;
  using block_ptr_t = block_bag_t::ptr_t;

  struct MemBlock
  {
    VkDeviceSize size, offset;
    mem_handle_t mem_handle;
    block_ptr_t phys_next = nullptr, phys_prev = nullptr;
    block_ptr_t list_next = nullptr, list_prev = nullptr;
    device_block_ptr_t device_memory_block;
    std::uint32_t mem_idx : c_mem_idx_bit_width;
    bool free : 1 = false; // Should represent at any time if the block is inserted in a free block chain
    bool dedicated : 1 = false;
  };

  using mem_block_t = MemBlock;

  struct SecondaryBin
  {
    bit_field_t free = 0;
    std::array<block_ptr_t, c_sec_bin_size> list_heads; // Index 0 are smallest blocks
  };

  using secondary_bin_t = SecondaryBin;

  struct PrimaryBin
  {

    using addr_t = std::pair<std::uint32_t, std::uint32_t>;

    bit_field_t free = 0;
    std::array<secondary_bin_t, c_prim_bin_size> sec_bins; // index 0 are smallest blocks

    // Address of the list of free blocks that would contain a block of given size
    static addr_t addr(VkDeviceSize size)
    {
      std::uint32_t prim_bin = int_log2(size >> c_log_smallest_block_size);

      VkDeviceSize sec_bin_span, sec_bin_smallest_size;

      if(0 == prim_bin)
      {
        sec_bin_span = c_smallest_block_size << 1;
        sec_bin_smallest_size = 0;
      }
      else
      {
        sec_bin_span = 1 << (prim_bin + c_log_smallest_block_size);
        sec_bin_smallest_size = sec_bin_span;
      }

      return {prim_bin, c_sec_bin_size * (size - sec_bin_smallest_size) / sec_bin_span};
    }

    auto &head_ptr_at(const addr_t &addr) { return sec_bins[addr.first].list_heads[addr.second]; }

    void set_free_flag(const addr_t &addr)
    {
      free |= 1ull << addr.first;
      sec_bins[addr.first].free |= 1ull << addr.second;
    }

    void unset_free_flag(const addr_t &addr)
    {
      sec_bins[addr.first].free &= ~(1ull << addr.second);
      if(!sec_bins[addr.first].free) free &= ~(1ull << addr.first);
    }
  };

  using primary_bin_t = PrimaryBin;

  struct alignas(64) MemoryPool
  {
    std::mutex alloc_mutex;
    primary_bin_t prim_bin;
    block_bag_t bag;
    device_blocks_t device_blocks;
    device_block_ptr_t first_device_block = nullptr;

    std::atomic<void*> deferred_free_head{nullptr};
    std::atomic<std::uint32_t> deferred_free_count{0};
    std::atomic<VkDeviceSize> deferred_free_bytes{0};
  };

  std::array<MemoryPool, c_n_mem_types> m_pools;

  bool m_enable_device_address = false;

  // Locked helpers (caller must hold m_pools[idx].alloc_mutex)
  block_ptr_t allocate_fresh_block(std::uint32_t index);
  device_block_ptr_t allocate_device_block(std::uint32_t index, VkDeviceSize size = c_largest_block_size, void* pnext = nullptr);
  void free_device_block(device_block_ptr_t block);
  void insert_block(std::uint32_t mem_idx, block_ptr_t block) { insert_block(mem_idx, block, PrimaryBin::addr(block->size)); }
  void insert_block(std::uint32_t mem_idx, block_ptr_t block, PrimaryBin::addr_t addr);
  block_ptr_t get_block(std::uint32_t mem_idx, VkDeviceSize size);
  block_ptr_t split_block(VkDeviceSize newsize, block_ptr_t block);
  block_ptr_t merge_insert(block_ptr_t block);
  void free_immediate_locked(block_ptr_t b);
  void free_dedicated_locked(block_ptr_t b);
  void drain_deferred_frees_locked(std::uint32_t mem_idx);

  /* Queue block for deferred free (lock-free; Block should be unmapped!) */
  void free(block_ptr_t b);

  // Allocate Memory
  block_ptr_t allocate_inner(std::uint32_t mem_idx, VkDeviceSize size, VkDeviceSize alignment);

  // Flush post check
  void flush_inner(block_ptr_t b);
  void flush_range_inner(block_ptr_t b, VkDeviceSize offset, VkDeviceSize size);

  // Invalidate post check
  void invalidate_inner(block_ptr_t b);
  void invalidate_range_inner(block_ptr_t b, VkDeviceSize offset, VkDeviceSize size);

  // Remove block from list of free blocks of its pool
  void remove_free_list(block_ptr_t removed);


public:
  void set_device_address_enabled(bool enabled = true) { m_enable_device_address = enabled; }

  // Raw Allocated Memory handle, exposing block property access
  class AllocatedMemory : block_ptr_t {
    friend Allocator;

    using base_t = block_ptr_t;

    AllocatedMemory(block_ptr_t b) : base_t(b) {}

    const base_t &base() const { return static_cast<const block_ptr_t &>(*this); }

    AllocatedMemory(std::nullptr_t) : base_t() {}

    AllocatedMemory &operator=(std::nullptr_t)
    {
      base_t::operator=(nullptr);
      return *this;
    }

  public:
    using base_t::operator bool;

    AllocatedMemory() {}

    mem_handle_t memory() const { return base()->mem_handle; }

    VkDeviceSize offset() const { return base()->offset; }

    VkDeviceSize size() const { return base()->size; }

    bool visible() const { return base()->device_memory_block->visible; }

    bool coherent() const { return base()->device_memory_block->coherent; }
  };

  using allocated_memory_t = AllocatedMemory;

  /** Allocate memory with given index, size, alignment. Use find_mem_index to easily determine memory index
   * On vulkan exception in memory allocation, state is unchanged.
   *
   * for image or buffer allocation, prefer allocate_bind methods that handle binding and dedicated allocations.
   * */
  [[nodiscard]]
  allocated_memory_t allocate(std::uint32_t mem_idx, VkDeviceSize s, VkDeviceSize alignment = 1)
  {
    if(s >= c_largest_block_size) return allocate_dedicated(mem_idx, s);

    return allocate_inner(mem_idx, s, alignment);
  }

  /** Allocate memory for given requirements with given memory property bits
   */
  [[nodiscard]]
  allocated_memory_t allocate(const VkMemoryRequirements &mr, VkMemoryPropertyFlags mf)
  { return allocate(find_mem_index(mr, mf), mr.size, mr.alignment); }

  /** Allocate dedicated memory */
  [[nodiscard]]
  allocated_memory_t allocate_dedicated(uint32_t mem_idx, VkDeviceSize s, void* pnext = nullptr);

  [[nodiscard]]
  allocated_memory_t allocate_dedicated(const VkMemoryRequirements &mr, VkMemoryPropertyFlags mf, void* pnext = nullptr)
  { return allocate_dedicated(find_mem_index(mr, mf), mr.size, pnext); }

  void free_dedicated(block_ptr_t b) { free(b); }

  /** Opportunistically drain deferred frees across idle memory pools (non-blocking). */
  void collect();

  /** Flush mapped memory.
   * Already checks if memory is coherent to avoid superfluous API calls.*/
  void flush(block_ptr_t block)
  {
    if(block->device_memory_block->coherent) return;

    flush_inner(block);
  }

  /** Flush a sub-range of mapped memory.
   * Already checks if memory is coherent to avoid superfluous API calls.*/
  void flush(block_ptr_t block, VkDeviceSize offset, VkDeviceSize size)
  {
    if(block->device_memory_block->coherent) return;

    flush_range_inner(block, offset, size);
  }

  /** Map memory block to host memory (or compute pointer from already mapped) */
  char* map(block_ptr_t block);

  /** Unmap memory block */
  void unmap(block_ptr_t block);

  /** Invalidate mapped memory.
   * Already checks if memory is coherent to avoid superfluous API calls.*/
  void invalidate(block_ptr_t block)
  {
    if(block->device_memory_block->coherent) return;
    invalidate_inner(block);
  }

  /** Invalidate a sub-range of mapped memory.
   * Already checks if memory is coherent to avoid superfluous API calls.*/
  void invalidate(block_ptr_t block, VkDeviceSize offset, VkDeviceSize size)
  {
    if(block->device_memory_block->coherent) return;
    invalidate_range_inner(block, offset, size);
  }

  /** Owned memory handle, non copyable. Ensures unique ownership of memory handle and no duplication
   * Similar role to what would be VkHandle<VkDeviceMemory>
   * \warning Does not ensure automatical freeing / release of memory !
   * */
  class OwnedMemory : allocated_memory_t,
                      NonCopyable {
    using base_t = allocated_memory_t;

    base_t &base() { return static_cast<base_t &>(*this); }

    const base_t &base() const { return static_cast<const base_t &>(*this); }

    friend Allocator;

  public:
    using base_t::memory, base_t::offset, base_t::size, base_t::visible, base_t::coherent, base_t::operator bool;

    OwnedMemory() {}

    OwnedMemory(OwnedMemory &&from) : allocated_memory_t(std::exchange(from.base(), {})) {}

    OwnedMemory(allocated_memory_t &&am) : allocated_memory_t(am) {}

    OwnedMemory &operator=(allocated_memory_t &&rhs)
    {
      base_t::operator=(rhs);
      return *this;
    }

    OwnedMemory &operator=(OwnedMemory &&rhs)
    {
      base() = std::exchange(rhs.base(), {});
      return *this;
    }

    ~OwnedMemory() {}

    OwnedMemory(std::nullptr_t) : base_t() {}

    OwnedMemory &operator=(std::nullptr_t)
    {
      base_t::operator=(nullptr);
      return *this;
    }
  };

  using owned_memory_t = OwnedMemory;

  auto map(const owned_memory_t &b) { return map(b.base()); }

  void unmap(const owned_memory_t &b) { unmap(b.base()); }

  void flush(const owned_memory_t &b) { flush(b.base()); }

  void flush(const owned_memory_t &b, VkDeviceSize offset, VkDeviceSize size) { flush(b.base(), offset, size); }

  void invalidate(const owned_memory_t &b) { invalidate(b.base()); }

  void invalidate(const owned_memory_t &b, VkDeviceSize offset, VkDeviceSize size) { invalidate(b.base(), offset, size); }

  // Free memory
  void free(allocated_memory_t am)
  {
    if(am) free(am.base());
  }

  // Free memory
  void free(owned_memory_t &om)
  {
    if(om)
    {
      free(om.base());
      om = nullptr;
    }
  }

  void free(const owned_memory_t &om)
  {
    if(om) free(om.base());
  }

  VkDevice device() const { return m_device; }

  void destroy();

  ~Allocator() { destroy(); }

  std::uint32_t find_mem_index(const VkMemoryRequirements &mr, VkMemoryPropertyFlags props)
  {
    std::uint32_t bit(1);
    for(std::uint32_t idx(0); idx != m_mem_props.memoryTypeCount; ++idx)
    {
      if(bit & mr.memoryTypeBits && (props & m_mem_props.memoryTypes[idx].propertyFlags) == props) return idx;
    }

    throw std::runtime_error("No matching memory type");
  }

  /*! TODO: Function to check existence of memory type w/ given flags / try allocation function; custom not found memory type exception
   *	\todo Function to check existence of memory type w/ given flags / try allocation function; custom not found memory type exception
   */

  /** Allocate & bind for given objects w/ offset */
  [[nodiscard]]
  allocated_memory_t allocate_bind(VkBuffer buffer, VkMemoryPropertyFlags props, VkDeviceSize alignment = 1)
  {
    VkBufferMemoryRequirementsInfo2 bmri{VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2, nullptr, buffer};

    VkMemoryDedicatedRequirements mdr{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS, nullptr, 0, 0};

    VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &mdr, {}};

    vkGetBufferMemoryRequirements2(device(), &bmri, &mr);

    allocated_memory_t mem;

    if(mdr.requiresDedicatedAllocation || mdr.prefersDedicatedAllocation)
    {
      VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, VK_NULL_HANDLE, buffer};

      mem = allocate_dedicated(mr.memoryRequirements, props, &dai);
    }
    else
    {
      mr.memoryRequirements.alignment = std::max(mr.memoryRequirements.alignment, alignment);

      mem = allocate(mr.memoryRequirements, props);
    }
    vkBindBufferMemory(device(), buffer, mem.memory(), mem.offset());

    return mem;
  }

  [[nodiscard]]
  allocated_memory_t allocate_bind(VkImage image, VkMemoryPropertyFlags props)
  {
    VkImageMemoryRequirementsInfo2 imri{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2, nullptr, image};

    VkMemoryDedicatedRequirements mdr{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS, nullptr, 0, 0};

    VkMemoryRequirements2 mr{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &mdr, {}};

    vkGetImageMemoryRequirements2(device(), &imri, &mr);

    allocated_memory_t mem;

    if(mdr.requiresDedicatedAllocation == VK_TRUE || mdr.prefersDedicatedAllocation == VK_TRUE)
    {
      VkMemoryDedicatedAllocateInfo dai{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, image, VK_NULL_HANDLE};

      mem = allocate_dedicated(mr.memoryRequirements, props, &dai);
    }
    else
    {
      mem = allocate(mr.memoryRequirements, props);
    }

    vkBindImageMemory(device(), image, mem.memory(), mem.offset());

    return mem;
  }

protected:
  Allocator() {}

  void init(VkDevice dev, VkPhysicalDevice pdev);
};

} // namespace Vroum3d::Core

#endif
