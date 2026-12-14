# Explored Files & Structure

## `vroum3d/core/objects.h`
- **Responsibility:** RAII wrappers around Vulkan memory-backed objects, command pools/buffers, synchronization primitives, and descriptor pools.
- **Key Symbols:**
  - `MemoryBackedObject`: Base holding `Allocator* m_allocator` and `Allocator::owned_memory_t m_mem`, with `map()`, `flush_unmap()`, `flush()`, `unmap()`, `invalidate()`, `destroy()`.
  - `Buffer : MemoryBackedObject`: Owns `VkHandle<VkBuffer>`. Supports two-phase initialization via `Buffer(Allocator&)` + `create_buffer(size, usage, mem_props, alignment)` (prefer `create_buffer` over move-assigning a temporary `Buffer(...)` onto an uncreated `Buffer`).
  - `Image : MemoryBackedObject`: Owns `VkHandle<VkImage>`. Supports `Image(Allocator&)` + `create_image(...)`.
  - `ImageAndView : Image`: Owns `VkHandle<VkImageView>`. Supports `ImageAndView(Allocator&)` + `create_image_and_view(...)` / `create_view(...)`.
  - `CommandPool`: Owns `VkHandle<VkCommandPool>`, `reset()`.
  - `CommandBufferRef<HandleType>` / `CommandBuffer` / `CommandBufferVector`: Recording helpers (`begin_primary`, `end`, `cmd(fn, args...)`, `begin_rendering`, `end_rendering`, `bind_graphics_pipeline`, `reset`).
  - `Fence`: Owns `VkHandle<VkFence>`, `wait()`.
  - `DescriptorPool`: Owns `VkDevice` and `VkHandle<VkDescriptorPool>` for automatic destruction. Provides `allocate_descriptor_set(layout)`, `allocate_descriptor_set(layout, var_size)`, `allocate_descriptor_sets(layouts, out, pnext/var_sizes)`, and `reset()`.
  - `Semaphore`: Binary and timeline semaphores (`create_semaphore`, `get_counter_value`, `wait`).
- **Cross-File Links & Invariants:** All `Buffer`/`Image` allocations route through `Core::Allocator` (`Instance` inherits `Allocator`). Destroy order is handled by RAII destructors; `create_*` methods must only be called on uncreated (or previously `destroy()`ed) objects.
