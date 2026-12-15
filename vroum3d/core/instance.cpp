#include "instance.h"

#include "../version.h"
#include "../volk_wrapper.h"
#include "objects.h"
#include "vkutil.h"

#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <vulkan/vulkan_core.h>

using namespace Vroum3d::Core;

void Queue::init(VkDevice dev, VkQueue handle, std::uint32_t family_index)
{
  destroy();
  m_device = dev;
  m_handle = handle;
  m_family_index = family_index;
  m_next_value.store(0, std::memory_order_relaxed);

  VkSemaphoreTypeCreateInfo tci{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0};
  VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &tci, 0};
  vk_check(vkCreateSemaphore(m_device, &sci, nullptr, &m_timeline_sem));
}

void Queue::destroy()
{
  if(m_timeline_sem != VK_NULL_HANDLE && m_device != VK_NULL_HANDLE)
  {
    vkDestroySemaphore(m_device, m_timeline_sem, nullptr);
    m_timeline_sem = VK_NULL_HANDLE;
  }
  m_handle = VK_NULL_HANDLE;
  m_device = VK_NULL_HANDLE;
}

std::uint64_t Queue::submit(std::uint32_t submit_count, const VkSubmitInfo2* submits, VkFence fence)
{
  if(submit_count == 0)
    return 0;

  std::vector<VkSubmitInfo2> patched(submits, submits + submit_count);
  auto &last = patched.back();
  std::vector<VkSemaphoreSubmitInfo> signals;
  if(last.signalSemaphoreInfoCount > 0 && last.pSignalSemaphoreInfos)
    signals.assign(last.pSignalSemaphoreInfos, last.pSignalSemaphoreInfos + last.signalSemaphoreInfoCount);

  std::lock_guard<std::mutex> lock(m_mutex);
  const std::uint64_t ticket = m_next_value.fetch_add(1, std::memory_order_relaxed) + 1;
  signals.push_back(VkSemaphoreSubmitInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, m_timeline_sem, ticket, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0});
  last.signalSemaphoreInfoCount = std::uint32_t(signals.size());
  last.pSignalSemaphoreInfos = signals.data();

  vk_check(vkQueueSubmit2(m_handle, submit_count, patched.data(), fence));
  return ticket;
}

void Queue::submit_legacy(std::uint32_t submit_count, const VkSubmitInfo* submits, VkFence fence)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  vk_check(vkQueueSubmit(m_handle, submit_count, submits, fence));
}

VkResult Queue::present(const VkPresentInfoKHR &present_info)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  return vkQueuePresentKHR(m_handle, &present_info);
}

void Queue::wait_idle()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  vk_check(vkQueueWaitIdle(m_handle));
}

void Queue::wait(std::uint64_t ticket, std::uint64_t timeout_ns) const
{
  if(ticket == 0)
    return;

  VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, nullptr, 0, 1, &m_timeline_sem, &ticket};
  vk_check(vkWaitSemaphores(m_device, &wi, timeout_ns));
}

bool Queue::is_done(std::uint64_t ticket) const
{
  if(ticket == 0)
    return true;

  std::uint64_t val = 0;
  vk_check(vkGetSemaphoreCounterValue(m_device, m_timeline_sem, &val));
  return val >= ticket;
}

Queue* Instance::find_or_create_queue(VkQueue handle, std::uint32_t family_index)
{
  for(auto &q: m_queues)
    if(q->handle() == handle)
      return q.get();

  m_queues.push_back(std::make_unique<Queue>(m_dev, handle, family_index));
  return m_queues.back().get();
}

Queue &Instance::queue_for(VkQueue q) const
{
  if(q == VK_NULL_HANDLE)
    return *m_gq_obj;
  for(const auto &ptr: m_queues)
    if(ptr->handle() == q)
      return *ptr;
  return *m_gq_obj;
}

void DisplayInstance::destroy()
{
  if(m_dev != VK_NULL_HANDLE)
    vkDeviceWaitIdle(m_dev);

  for(auto &frame_sync: m_frame_sync)
  {
    frame_sync.image_avail_sem.destroy_with([&](VkSemaphore sem) { vkDestroySemaphore(device(), sem, nullptr); });
    frame_sync.render_done_fence.destroy_with([&](VkFence fnc) { vkDestroyFence(device(), fnc, nullptr); });
  }

  destroy_depth_images();

  for(auto &elem: m_sw_frames)
  {
    elem.view.destroy_with([&](auto v) { vkDestroyImageView(device(), v, nullptr); });
    elem.render_done_sem.destroy_with([&](auto s) { vkDestroySemaphore(device(), s, nullptr); });
  }

  m_sw_frames.clear();
  m_sw.destroy_with([&](auto sw) { vkDestroySwapchainKHR(m_dev, sw, nullptr); });
  m_surf.destroy_with([&](auto surf) { vkDestroySurfaceKHR(m_inst, surf, nullptr); });

  Instance::destroy();
}

void Instance::destroy()
{
  if(m_dev != VK_NULL_HANDLE)
    vkDeviceWaitIdle(m_dev);

  m_transfer_pool.destroy_with([&](auto pl) { vkDestroyCommandPool(m_dev, pl, nullptr); });
  m_queues.clear();
  m_tq_obj = nullptr;
  m_gq_obj = nullptr;
  m_cq_obj = nullptr;
  Allocator::destroy();
  m_dev.destroy_with([&](auto dev) { vkDestroyDevice(dev, nullptr); });
  debug_data_t::destroy(m_inst);
  m_inst.destroy_with([&](auto inst) { vkDestroyInstance(inst, nullptr); });
}

void Instance::create_instance(ExtensionsLayers &&el, void* instance_pnext)
{
  vk_check(volkInitialize());

  std::vector<VkLayerProperties> lprops = wrap_enumerate(vkEnumerateInstanceLayerProperties);

  auto proc_lay = [&](const char* elem) {
    if(!std::any_of(lprops.begin(), lprops.end(), [elem](const VkLayerProperties &lp) { return std::strcmp(elem, lp.layerName) == 0; }))
    {
      log("Missing extension ", elem);
      throw std::runtime_error("Missing extension");
    }

    auto lay_exts = wrap_enumerate(vkEnumerateInstanceExtensionProperties, elem);

    for(const auto &ext: lay_exts)
      if(!std::any_of(el.exts.begin(), el.exts.end(), [ext](const std::string &s) { return s == ext.extensionName; }))
        el.exts.emplace_back(ext.extensionName);
  };

  for(auto elem: el.lays) proc_lay(elem.c_str());

  VkApplicationInfo appi = {VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "Vroum3d App", VK_MAKE_VERSION(0, 0, 0), "Vroum3d", Version::eng_ver, Version::vk_api_ver};

  std::vector<const char*> lays;
  lays.reserve(el.lays.size());
  for(const auto &elem: el.lays) lays.emplace_back(elem.c_str());

  std::vector<const char*> exts;
  exts.reserve(el.exts.size());
  for(const auto &elem: el.exts) exts.emplace_back(elem.c_str());

  VkInstanceCreateInfo nfo = {
    VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, instance_pnext, 0, &appi, std::uint32_t(lays.size()), lays.data(), std::uint32_t(exts.size()), exts.data()};

  vk_check(vkCreateInstance(&nfo, nullptr, &m_inst));

  volkLoadInstance(m_inst);
}

void InstanceDebugData<true>::create_dbg_mesg(VkInstance inst, const VkDebugUtilsMessengerCreateInfoEXT &ci)
{
  PFN_vkCreateDebugUtilsMessengerEXT fn = reinterpret_cast<decltype(fn)>(vkGetInstanceProcAddr(inst, "vkCreateDebugUtilsMessengerEXT"));

  check(fn);

  vk_check(fn(inst, &ci, nullptr, &m_dbg_messenger));
}

void Instance::create_device(const std::vector<std::string> &exts, VkSurfaceKHR surf, void* device_pnext)
{
  auto queues = wrap_enumerate(vkGetPhysicalDeviceQueueFamilyProperties, m_pdev);

  int it(-1), ip(-1), ig(-1), ic(-1);
  {
    int idx = 0;
    for(const auto &elem: queues)
    {
      if((elem.queueFlags & VK_QUEUE_TRANSFER_BIT && it == -1) || elem.queueFlags == VK_QUEUE_TRANSFER_BIT)
        it = idx;
      if((elem.queueFlags & VK_QUEUE_GRAPHICS_BIT && ig == -1) || elem.queueFlags == VK_QUEUE_GRAPHICS_BIT)
        ig = idx;
      if((elem.queueFlags & VK_QUEUE_COMPUTE_BIT && ic == -1) || elem.queueFlags == VK_QUEUE_COMPUTE_BIT)
        ic = idx;

      if(surf != VK_NULL_HANDLE)
      {
        VkBool32 supp;
        vk_check(vkGetPhysicalDeviceSurfaceSupportKHR(m_pdev, idx, surf, &supp));

        if(supp && ip == -1)
          ip = idx;
      }

      ++idx;
    }
  }

  if(it == -1 || ig == -1)
    throw std::runtime_error("missing queue");

  std::vector<VkDeviceQueueCreateInfo> dqis;
  const bool separate_gfx_transfer = (queues[ig].queueCount >= 2);
  const std::array<float, 2> prios{1.0f, 1.0f};

  {
    std::vector<std::uint32_t> idxes;
    auto ens_idx = [&](std::uint32_t idx) {
      if(idxes.end() == std::find(idxes.begin(), idxes.end(), idx))
        idxes.push_back(idx);
    };

    if(ig != -1)
      ens_idx(ig);

    if(ic != -1)
      ens_idx(ic);

    if(surf != VK_NULL_HANDLE && ip != -1)
      ens_idx(ip);

    dqis.resize(idxes.size());

    auto iteri = idxes.begin();
    auto iterq = dqis.begin();

    for(; iteri != idxes.end(); iteri++, iterq++)
    {
      const std::uint32_t count = (*iteri == std::uint32_t(ig) && separate_gfx_transfer) ? 2u : 1u;
      *iterq = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, *iteri, count, prios.data()};
    }
  }

  // Check device extension support and add dependencies

  auto extensions = wrap_enumerate(vkEnumerateDeviceExtensionProperties, m_pdev, nullptr);

  std::vector<const char*> exts_c_str;

  auto proc_ext = [&](const char* ext_name) {
    if(std::any_of(exts_c_str.begin(), exts_c_str.end(), [&](const char* name) { return strcmp(ext_name, name) == 0; }))
      return;

    exts_c_str.push_back(ext_name);

    if(auto ext_iter = std::find_if(extensions.begin(), extensions.end(), [&](VkExtensionProperties &props) { return strcmp(props.extensionName, ext_name) == 0; });
       ext_iter == extensions.end())
      throw std::runtime_error(std::format("Unsupported extension : {}", ext_name));
  };

  exts_c_str.reserve(exts.size());

  for(const auto &elem: exts) proc_ext(elem.c_str());

  VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, device_pnext,      0,      std::uint32_t(dqis.size()), dqis.data(), 0, nullptr,
                        std::uint32_t(exts.size()),           exts_c_str.data(), nullptr};

  vk_check(vkCreateDevice(m_pdev, &di, nullptr, &m_dev));
  volkLoadDevice(m_dev);

  vkGetDeviceQueue(m_dev, ig, 0, &m_gq);
  m_gq_obj = find_or_create_queue(m_gq, ig);
  m_gi = ig;

  if(separate_gfx_transfer)
  {
    vkGetDeviceQueue(m_dev, ig, 1, &m_tq);
    m_ti = ig;
  }
  else
  {
    m_tq = m_gq;
    m_ti = ig;
  }
  m_tq_obj = find_or_create_queue(m_tq, m_ti);

  if(ic != -1)
  {
    vkGetDeviceQueue(m_dev, ic, 0, &m_cq);
    m_cq_obj = find_or_create_queue(m_cq, ic);
  }
  m_ci = ic;

  Allocator::init(m_dev, m_pdev);
}

void DisplayInstance::create_surf(SDL_Window* wind)
{
  check(SDL_Vulkan_CreateSurface(wind, m_inst, nullptr, &m_surf));
  int w, h;
  SDL_GetWindowSize(wind, &w, &h);
  m_w = w, m_h = h;
}

void DisplayInstance::create_sw()
{
  find_sw_info();

  VkSurfaceCapabilitiesKHR caps;
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_pdev, m_surf, &caps);

  VkSwapchainCreateInfoKHR swi{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                               nullptr,
                               0,
                               m_surf,
                               caps.minImageCount,
                               m_sw_format.format,
                               m_sw_format.colorSpace,
                               caps.currentExtent,
                               1,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                               VK_SHARING_MODE_EXCLUSIVE,
                               0,
                               nullptr,
                               VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
                               VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                               m_sw_pres_mode,
                               VK_TRUE,
                               VK_NULL_HANDLE};

  vk_check(vkCreateSwapchainKHR(m_dev, &swi, nullptr, &m_sw));

  m_w = caps.currentExtent.width;
  m_h = caps.currentExtent.height;
}

void DisplayInstance::find_sw_info()
{
  auto forms = wrap_enumerate(vkGetPhysicalDeviceSurfaceFormatsKHR, m_pdev, m_surf);

  m_sw_format = forms[0];

  for(auto &elem: forms)
  {
    if(elem.format == VK_FORMAT_B8G8R8_SRGB)
    {
      m_sw_format = elem;
      break;
    }
  }

  auto modes = wrap_enumerate(vkGetPhysicalDeviceSurfacePresentModesKHR, m_pdev, m_surf);

  m_sw_pres_mode = VK_PRESENT_MODE_FIFO_KHR;

  for(auto &elem: modes)
  {
    if(elem == VK_PRESENT_MODE_MAILBOX_KHR)
    {
      m_sw_pres_mode = VK_PRESENT_MODE_MAILBOX_KHR;
      break;
    }
  }
}

void DisplayInstance::create_sw_views()
{
  auto sw_images = wrap_enumerate(vkGetSwapchainImagesKHR, m_dev, m_sw);

  m_sw_frames.reserve(sw_images.size());

  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};

  VkImageViewCreateInfo vi{
    VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, VK_NULL_HANDLE, VK_IMAGE_VIEW_TYPE_2D, m_sw_format.format, vkutil::components_id, vkutil::color_subres_plain};

  for(auto elem: sw_images)
  {
    vi.image = elem;

    m_sw_frames.emplace_back();
    auto &frame = m_sw_frames.back();

    frame.img = elem;
    vk_check(vkCreateImageView(m_dev, &vi, nullptr, &frame.view));

    vk_check(vkCreateSemaphore(device(), &si, nullptr, &frame.render_done_sem));
  }
}

void DisplayInstance::create_depth_images()
{

  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                       nullptr,
                       0,
                       VK_IMAGE_TYPE_2D,
                       m_depth_format,
                       {m_w, m_h, 1},
                       1,
                       1,
                       VK_SAMPLE_COUNT_1_BIT,
                       VK_IMAGE_TILING_OPTIMAL,
                       m_depth_image_usage,
                       VK_SHARING_MODE_EXCLUSIVE,
                       0,
                       nullptr,
                       VK_IMAGE_LAYOUT_UNDEFINED};

  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, VK_NULL_HANDLE, VK_IMAGE_VIEW_TYPE_2D, m_depth_format, vkutil::components_id,
                           {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};

  for(auto &elem: m_frame_sync)
  {
    vk_check(vkCreateImage(m_dev, &ii, nullptr, &elem.depth_image));

    elem.depth_mem = allocate_bind(elem.depth_image, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vi.image = elem.depth_image;

    vk_check(vkCreateImageView(m_dev, &vi, nullptr, &elem.depth_view));
  }
}

void DisplayInstance::find_depth_format()
{
  auto format_depth_supp = [&](VkFormat f) {
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(m_pdev, f, &props);

    return props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
  };

  m_depth_format = format_depth_supp(VK_FORMAT_D32_SFLOAT) ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_X8_D24_UNORM_PACK32;
}

void Instance::create_transfer_pool()
{
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, m_ti};

  vk_check(vkCreateCommandPool(m_dev, &pi, nullptr, &m_transfer_pool));
}

void DisplayInstance::submit_render_present(VkCommandBuffer cmd_buf)
{
  auto &sync = m_frame_sync[m_next_frame];
  auto &frame = m_sw_frames[sync.image_index];
  m_next_frame = (m_next_frame + 1) % c_frames_in_flight;

  vk_check(vkResetFences(m_dev, 1, &sync.render_done_fence));

  VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, cmd_buf, 0};

  VkSemaphoreSubmitInfo ssiw{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, sync.image_avail_sem, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0};

  VkSemaphoreSubmitInfo ssis{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, frame.render_done_sem, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};

  VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2, nullptr, 0, 1, &ssiw, 1, &cbi, 1, &ssis};

  m_gq_obj->submit(si, sync.render_done_fence);

  VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &frame.render_done_sem, 1, &m_sw, &sync.image_index, nullptr};

  auto res = m_pq_obj->present(pi);

  switch(res)
  {
  case VK_SUBOPTIMAL_KHR:
  case VK_ERROR_OUT_OF_DATE_KHR: resize(); break;
  default: vk_check(res);
  }
}

void Instance::quick_submit(VkCommandBuffer cmd_buf, VkQueue queue)
{
  VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, cmd_buf, 0};

  VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2, nullptr, 0, 0, nullptr, 1, &cbi, 0, nullptr};

  Queue &q = queue_for(queue);
  const std::uint64_t ticket = q.submit(si);
  q.wait(ticket);
}

void DisplayInstance::begin_rendering(VkCommandBuffer cmd_buf, bool secondary_contents, VkClearColorValue clear_color_value, float depth_clear_value,
                                      VkAttachmentStoreOp depth_store_op, bool load_attachments)
{
  std::array<VkImageMemoryBarrier2, 2> barriers = {{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                     nullptr,
                                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                     load_attachments ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VkAccessFlags2(0),
                                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                                     load_attachments ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                                                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                                     0,
                                                     0,
                                                     sw_image(next_swapchain_frame()),
                                                     {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}},
                                                    {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                     nullptr,
                                                     load_attachments ? VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT : VkPipelineStageFlags2(0),
                                                     load_attachments ? VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VkAccessFlags2(0),
                                                     VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                                                     VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                                     load_attachments ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                                                     VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                     0,
                                                     0,
                                                     depth_image(),
                                                     {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}}}};

  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, barriers.size(), barriers.data()};

  vkCmdPipelineBarrier2(cmd_buf, &di);

  VkRenderingAttachmentInfo catt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                 nullptr,
                                 sw_view(next_swapchain_frame()),
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_RESOLVE_MODE_NONE,
                                 VK_NULL_HANDLE,
                                 VK_IMAGE_LAYOUT_UNDEFINED,
                                 load_attachments ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
                                 VK_ATTACHMENT_STORE_OP_STORE,
                                 {.color = clear_color_value}};

  VkRenderingAttachmentInfo datt{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                 nullptr,
                                 depth_view(),
                                 VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL_KHR,
                                 VK_RESOLVE_MODE_NONE,
                                 VK_NULL_HANDLE,
                                 VK_IMAGE_LAYOUT_UNDEFINED,
                                 load_attachments ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
                                 depth_store_op,
                                 {.depthStencil = {depth_clear_value, 1}}};

  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO,
                     nullptr,
                     secondary_contents ? VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT : VkRenderingFlagBits(0),
                     {{0, 0}, {w(), h()}},
                     1,
                     0,
                     1,
                     &catt,
                     &datt,
                     nullptr};

  vkCmdBeginRendering(cmd_buf, &ri);
}

void DisplayInstance::end_rendering(VkCommandBuffer cmd_buf, bool transition_to_present)
{
  vkCmdEndRendering(cmd_buf);

  if(!transition_to_present)
    return;

  std::array<VkImageMemoryBarrier2, 1> bars = {{{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                                 nullptr,
                                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                                 0,
                                                 0,
                                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                                 0,
                                                 0,
                                                 sw_image(next_swapchain_frame()),
                                                 {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}}};

  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, bars.size(), bars.data()};

  vkCmdPipelineBarrier2(cmd_buf, &di);
}

void DisplayInstance::get_present_queue()
{
  std::uint32_t n_queues;
  vkGetPhysicalDeviceQueueFamilyProperties(pdev(), &n_queues, nullptr);

  int ip(-1);
  {
    for(int idx = 0; idx != int(n_queues); ++idx)
    {
      VkBool32 supp;
      vk_check(vkGetPhysicalDeviceSurfaceSupportKHR(m_pdev, idx, m_surf, &supp));

      if(supp && ip == -1)
        ip = idx;
    }
  }

  if(ip == -1)
    throw std::runtime_error("No present support!");

  vkGetDeviceQueue(device(), ip, 0, &m_pq);
  m_pq_obj = find_or_create_queue(m_pq, ip);
}

void DisplayInstance::resize()
{
  m_resized = true;

  VkSurfaceCapabilitiesKHR surf_cap;
  vk_check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pdev(), m_surf, &surf_cap));

  m_pq_obj->wait_idle();

  destroy_swapchain();
  destroy_depth_images();

  create_sw();
  create_sw_views();
  create_depth_images();
}

void DisplayInstance::destroy_swapchain()
{
  for(auto &elem: m_sw_frames)
  {
    elem.view.destroy_with([&](auto v) { vkDestroyImageView(device(), v, nullptr); });
    elem.render_done_sem.destroy_with([&](auto s) { vkDestroySemaphore(device(), s, nullptr); });
  }

  m_sw_frames.clear();

  m_sw.destroy_with([&] { vkDestroySwapchainKHR(device(), m_sw, nullptr); });
}

void DisplayInstance::destroy_depth_images()
{
  for(auto &elem: m_frame_sync)
  {
    elem.depth_view.destroy_with([&](auto v) { vkDestroyImageView(device(), v, nullptr); });
    elem.depth_image.destroy_with([&](auto im) { vkDestroyImage(device(), im, nullptr); });

    free(elem.depth_mem);
  }
}

void DisplayInstance::create_frame_sync()
{
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};

  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};

  for(auto &elem: m_frame_sync)
  {
    vk_check(vkCreateSemaphore(device(), &si, nullptr, &elem.image_avail_sem));
    vk_check(vkCreateFence(device(), &fi, nullptr, &elem.render_done_fence));
  }

  create_depth_images();
}
