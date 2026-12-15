#include "../vroum3d/vroum3d.h"

#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

using namespace Vroum3d;
using namespace Vroum3d::Core;

int main(int, char*[])
{
  Instance inst;

  constexpr std::size_t n_threads = 4;
  constexpr std::size_t n_iters = 25;
  constexpr VkDeviceSize buf_size = 4096;

  std::vector<std::thread> threads;
  threads.reserve(n_threads);

  for(std::size_t t = 0; t < n_threads; ++t)
  {
    threads.emplace_back([&, t]() {
      const bool use_transfer = (t % 2) == 0;
      const uint32_t q_idx = use_transfer ? inst.transfer_queue_index() : inst.graphic_queue_index();
      VkQueue q = use_transfer ? inst.transfer_queue() : inst.graphics_queue();

      CommandPool pool(inst, q_idx, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT);
      CommandBuffer cmd(inst, pool);

      Buffer staging(inst, buf_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
      Buffer dst(inst, buf_size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

      for(std::size_t i = 0; i < n_iters; ++i)
      {
        const uint32_t pattern = uint32_t((t << 16) | i);
        {
          uint32_t* p = reinterpret_cast<uint32_t*>(staging.map());
          for(std::size_t k = 0; k < buf_size / sizeof(uint32_t); ++k)
            p[k] = pattern + uint32_t(k);
          staging.unmap();
        }

        cmd.reset();
        cmd.begin_primary();
        VkBufferCopy copy{0, 0, buf_size};
        cmd.cmd(vkCmdCopyBuffer, staging.buffer(), dst.buffer(), 1u, &copy);
        cmd.end();

        inst.quick_submit(cmd.cmd_buf(), q);

        {
          const uint32_t* p = reinterpret_cast<const uint32_t*>(dst.map());
          check(p[0] == pattern);
          check(p[(buf_size / sizeof(uint32_t)) - 1] == pattern + uint32_t((buf_size / sizeof(uint32_t)) - 1));
          dst.unmap();
        }
      }
    });
  }

  for(auto &th: threads)
    th.join();

  return 0;
}
