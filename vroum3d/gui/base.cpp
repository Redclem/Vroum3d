#include "base.h"

#include "../core/objects.h"
#include "../core/pipeline_info.h"
#include "../core/vkutil.h"
#include "../math/vec.hpp"
#include "../volk_wrapper.h"
#include "element.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <format>
#include <locale>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vulkan/vulkan_core.h>

using namespace Vroum3d::Gui;
using namespace Vroum3d::Core;

struct GuiPipelineInfo : public RenderPipelineInformation
{
  using RenderPipelineInformation::RenderPipelineInformation;

  VkCompareOp depth_compare_op() const { return VK_COMPARE_OP_ALWAYS; }

  VkBool32 depth_test_enable() const { return VK_FALSE; }

  VkBool32 depth_write_enable() const { return VK_FALSE; }

  std::array<VkPipelineColorBlendAttachmentState, 1> blend_attachment_states() const
  {
    VkPipelineColorBlendAttachmentState cbas = {VK_TRUE,
                                                VK_BLEND_FACTOR_SRC_ALPHA,
                                                VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                VK_BLEND_OP_ADD,
                                                VK_BLEND_FACTOR_ONE,
                                                VK_BLEND_FACTOR_ONE,
                                                VK_BLEND_OP_ADD,
                                                VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};

    return {cbas};
  }
};

struct FillPipeInfo : public GuiPipelineInfo
{
  FillPipeInfo(PipelineResource &pr) : GuiPipelineInfo(pr, "gui_simple.vert.spv", "gui_fill.frag.spv", {{sizeof(Point)}}, {{0, 0}}) {}

  auto get_primitive_topology() const { return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; }
};

struct TexturedPipeInfo : public GuiPipelineInfo
{


  TexturedPipeInfo(PipelineResource &pr) : GuiPipelineInfo(pr, "gui_uv.vert.spv", "gui_textured.frag.spv", {{sizeof(TexturedPoint)}}, {{0, 0}, {0, sizeof(Point)}}) {}

  auto get_primitive_topology() const { return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; }
};

struct TextPipeInfo : public GuiPipelineInfo
{
  TextPipeInfo(PipelineResource &pr) : GuiPipelineInfo(pr, "gui_uv.vert.spv", "gui_text.frag.spv", {{sizeof(TexturedPoint)}}, {{0, 0}, {0, sizeof(Point)}}) {}

  auto get_primitive_topology() const { return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; }

  VkBool32 get_primitive_restart_enable() const { return VK_TRUE; }
};

Base::Base(DisplayInstance &inst, PipelineResource &pr) :
  m_instance(&inst), m_pipe_res(&pr), m_device(inst.device()), m_fill_pipe(pr, FillPipeInfo(pr)), m_textured_pipe(pr, TexturedPipeInfo(pr)),
  m_text_pipe(pr, TextPipeInfo(pr))
{ init_command_buffers(); }

void Base::destroy()
{
  instance()->wait_renders_done();

  m_desc_pool.destroy_with([&](VkDescriptorPool dp) { vkDestroyDescriptorPool(device(), dp, nullptr); });
  m_cmd_pool.destroy_with([&](auto cmdp) { vkDestroyCommandPool(m_device, cmdp, nullptr); });

  m_buffer.destroy_with([&](auto buf) { vkDestroyBuffer(m_device, buf, nullptr); });

  for(auto &[_, tex]: m_textures)
  {
    tex.view.destroy_with([&](auto v) { vkDestroyImageView(m_device, v, nullptr); });
    tex.img.destroy_with([&](auto im) { vkDestroyImage(m_device, im, nullptr); });
    m_instance->free(tex.mem);
  }

  m_textures.clear();

  if(m_buffer_mem)
  {
    instance()->unmap(m_buffer_mem);
    instance()->free(m_buffer_mem);
  }

  for(auto &[_, font]: m_fonts)
  {
    font.view.destroy_with([&](auto v) { vkDestroyImageView(m_device, v, nullptr); });
    font.img.destroy_with([&](auto im) { vkDestroyImage(m_device, im, nullptr); });
    m_instance->free(font.mem);
  }
}

void Base::init()
{
  for(auto &layer: m_layers)
  {
    if(layer.root) layer.root->init();
  }

  /** Gather texture and buffer memory requirements */

  std::vector<StbiPtr> textures;
  std::vector<font_bitmap_t> bitmaps;

  VkDeviceSize textures_size = load_textures(textures);
  VkDeviceSize fonts_size = load_font_bitmaps(bitmaps);

  VkDeviceSize buffer_upl_size = textures_size + fonts_size;

  for(auto elem = m_first_element; elem; elem = elem->next_element())
  {
    elem->set_buffer_offset(m_buffer_size);

    VkDeviceSize buf_size = elem->buffer_size();
    if(buf_size & (c_element_buffer_alignment_mask)) { buf_size = (buf_size + c_element_buffer_alignment_mask) & ~c_element_buffer_alignment_mask; }
    m_buffer_size += buf_size;
  }

  m_highlight_buffer_ofs = m_buffer_size;
  VkDeviceSize hl_size = sizeof(Element::RectRenderData);
  if(hl_size & c_element_buffer_alignment_mask) { hl_size = (hl_size + c_element_buffer_alignment_mask) & ~c_element_buffer_alignment_mask; }
  m_buffer_size += hl_size;

  buffer_upl_size += m_buffer_size;

  VkBufferCreateInfo bnfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                          nullptr,
                          0,
                          Instance::c_frames_in_flight * m_buffer_size,
                          VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          VK_SHARING_MODE_EXCLUSIVE,
                          0,
                          nullptr};

  vk_check(vkCreateBuffer(m_device, &bnfo, nullptr, &m_buffer));

  m_buffer_mem = m_instance->allocate_bind(m_buffer, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
  m_mapped_buffer_ptr = instance()->map(m_buffer_mem);

  Buffer buf(*m_instance, buffer_upl_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

  char* dt = reinterpret_cast<decltype(dt)>(buf.map());

  /** Bind and upload data */

  CommandBuffer upl_cmd(*m_instance);
  upl_cmd.begin_primary();

  VkDeviceSize ofs(0);

  write_texture_upload_commands(upl_cmd, textures, dt, buf, ofs);
  ofs += textures_size;
  write_font_upload_commands(upl_cmd, bitmaps, dt, buf, ofs);

  upl_cmd.end();

  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &upl_cmd.cmd_buf(), 0, nullptr};

  Fence fnc(*m_instance);

  m_instance->transfer_queue_obj().submit_legacy(1, &si, fnc.fence());

  create_descriptor_set();
  arrange();

  fnc.wait();
}

void Base::init_command_buffers()
{
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, m_instance->graphic_queue_index()};

  vk_check(vkCreateCommandPool(m_device, &pi, nullptr, &m_cmd_pool));

  m_cmd_bufs.resize(Instance::c_frames_in_flight);

  VkCommandBufferAllocateInfo cmdai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, m_cmd_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                    std::uint32_t(m_cmd_bufs.size())};

  vk_check(vkAllocateCommandBuffers(m_device, &cmdai, m_cmd_bufs.data()));
}

void Base::upload_buffers()
{
  VkDeviceSize buffer_ofs(m_buffer_size * instance()->next_frame());
  char* data_ptr = m_mapped_buffer_ptr + buffer_ofs;

  for(auto elem = m_first_element; elem; elem = elem->next_element()) { elem->upload_buffer(data_ptr); }

  if(m_hovered_elem && m_hovered_elem->highlight_color().w > 0.0f) Element::rect_write_buffer(data_ptr + m_highlight_buffer_ofs, m_hovered_elem->highlight_rect());
}

void Base::record_draws(Core::CommandBufferRef<> cmd_buf)
{
  VkDeviceSize buffer_ofs(m_buffer_size * instance()->next_frame());
  bool has_highlight = (m_hovered_elem && m_hovered_elem->highlight_color().w > 0.0f);

  Math::vec2 twice_inv_size = 2.0f / Math::vec2(instance()->w(), instance()->h());
  VkViewport vp{0, 0, float(instance()->w()), float(instance()->h()), 0.0, 1.0};
  VkRect2D scissor{{0, 0}, {instance()->w(), instance()->h()}};

  struct Pc
  {
    Math::vec4 color;
    Math::vec2 twice_inv_size;
    std::uint32_t texture_index;
  } pc;

  pc.twice_inv_size = twice_inv_size;

  auto to_vk_scissor = [&](const std::optional<Rect> &r) -> VkRect2D {
    if(!r) return scissor;
    std::int32_t x0 = std::clamp(std::int32_t(std::floor(r->x)), 0, std::int32_t(scissor.extent.width));
    std::int32_t y0 = std::clamp(std::int32_t(std::floor(r->y)), 0, std::int32_t(scissor.extent.height));
    std::int32_t x1 = std::clamp(std::int32_t(std::ceil(r->x + r->w)), x0, std::int32_t(scissor.extent.width));
    std::int32_t y1 = std::clamp(std::int32_t(std::ceil(r->y + r->h)), y0, std::int32_t(scissor.extent.height));
    return {{x0, y0}, {std::uint32_t(x1 - x0), std::uint32_t(y1 - y0)}};
  };

  auto draw_layer_commands = [&](const RenderCommands &rc) {
    if(rc.fills.size())
    {
      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, m_fill_pipe.pipeline());
      cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);

      for(auto cmd: rc.fills)
      {
        VkRect2D cmd_scissor = to_vk_scissor(cmd.scissor);
        cmd_buf.cmd(vkCmdSetScissor, 0, 1, &cmd_scissor);

        pc.color = cmd.color;
        cmd_buf.cmd(vkCmdPushConstants, m_fill_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, uint32_t(sizeof(pc)), &pc);

        cmd.buffer_ofs += buffer_ofs;
        cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &m_buffer, &cmd.buffer_ofs);
        cmd_buf.cmd(vkCmdDraw, cmd.n_vertex, 1, 0, 0);
      }
    }

    if(rc.textures.size())
    {
      pc.color = {1, 1, 1, 1};

      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, m_textured_pipe.pipeline());
      cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_textured_pipe.layout(), 0, 1, &m_tex_des_set, 0, nullptr);

      cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);

      for(auto cmd: rc.textures)
      {
        VkRect2D cmd_scissor = to_vk_scissor(cmd.scissor);
        cmd_buf.cmd(vkCmdSetScissor, 0, 1, &cmd_scissor);

        pc.texture_index = cmd.texture_id;
        cmd_buf.cmd(vkCmdPushConstants, m_textured_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, uint32_t(sizeof(pc)), &pc);

        cmd.buffer_ofs += buffer_ofs;
        cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &m_buffer, &cmd.buffer_ofs);
        cmd_buf.cmd(vkCmdDraw, cmd.n_vertex, 1, 0, 0);
      }
    }

    if(rc.texts.size())
    {
      cmd_buf.cmd(vkCmdBindPipeline, VK_PIPELINE_BIND_POINT_GRAPHICS, m_text_pipe.pipeline());
      cmd_buf.cmd(vkCmdBindDescriptorSets, VK_PIPELINE_BIND_POINT_GRAPHICS, m_text_pipe.layout(), 0, 1, &m_tex_des_set, 0, nullptr);

      cmd_buf.cmd(vkCmdSetViewport, 0, 1, &vp);

      for(auto cmd: rc.texts)
      {
        VkRect2D cmd_scissor = to_vk_scissor(cmd.scissor);
        cmd_buf.cmd(vkCmdSetScissor, 0, 1, &cmd_scissor);

        cmd.vertex_buffer_ofs += buffer_ofs;
        cmd.index_buffer_ofs += buffer_ofs;
        pc.color = cmd.color;
        pc.texture_index = cmd.texture_id;
        cmd_buf.cmd(vkCmdPushConstants, m_text_pipe.layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, uint32_t(sizeof(pc)), &pc);

        cmd_buf.cmd(vkCmdBindVertexBuffers, 0, 1, &m_buffer, &cmd.vertex_buffer_ofs);
        cmd_buf.cmd(vkCmdBindIndexBuffer, m_buffer, cmd.index_buffer_ofs, VK_INDEX_TYPE_UINT16);

        cmd_buf.cmd(vkCmdDrawIndexed, cmd.n_index, 1, 0, 0, 0);
      }
    }
  };

  auto record_highlight = [&](RenderCommands &rc) {
    std::optional<Rect> clip;
    for(const Element* p = m_hovered_elem->parent_element(); p; p = p->parent_element())
    {
      if(auto cr = p->child_clip_rect()) clip = clip ? RenderCommands::intersect_rects(*clip, *cr) : cr;
    }
    if(clip) rc.push_scissor(*clip);
    Element::rect_render(rc, m_highlight_buffer_ofs, m_hovered_elem->highlight_color());
    if(clip) rc.pop_scissor();
  };

  for(auto &layer: m_layers)
  {
    if(!layer.root || !layer.root->visible()) continue;

    m_render_commands.clear();
    layer.root->record_render_commands(m_render_commands);
    if(has_highlight && layer.root->is_or_contains(m_hovered_elem)) record_highlight(m_render_commands);

    draw_layer_commands(m_render_commands);
  }

  if(m_popup_elem && m_popup_elem->visible())
  {
    m_render_commands.clear();
    m_popup_elem->record_render_commands(m_render_commands);
    if(has_highlight && m_popup_elem->is_or_contains(m_hovered_elem)) record_highlight(m_render_commands);

    draw_layer_commands(m_render_commands);
  }
}

void Base::build_render_buffer()
{
  upload_buffers();

  auto cmd_buf = m_cmd_bufs[instance()->next_frame()];

  vk_check(vkResetCommandBuffer(cmd_buf, 0));

  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};

  vk_check(vkBeginCommandBuffer(cmd_buf, &bi));
  m_instance->begin_rendering(cmd_buf, false, {{1.0f, 1.0f, 1.0f, 0.0f}});

  record_draws(Core::CommandBufferRef<>(cmd_buf));

  instance()->end_rendering(cmd_buf);

  vk_check(vkEndCommandBuffer(cmd_buf));
}

void Base::render()
{
  if(!instance()->acquire_next_image()) return;

  build_render_buffer();

  instance()->submit_render_present(m_cmd_bufs[instance()->next_frame()]);
}

void Base::remove_layer(Element* elem)
{
  if(!elem) return;
  on_element_hidden(elem);
  std::erase_if(m_layers, [elem](const Layer &l) { return l.root == elem; });
}

void Base::clear_layers()
{
  for(const auto &l: m_layers)
  {
    if(l.root) on_element_hidden(l.root);
  }
  m_layers.clear();
}

void Base::on_element_hidden(const Element* elem)
{
  if(!elem) return;

  if(m_hovered_elem && elem->is_or_contains(m_hovered_elem))
  {
    m_hovered_elem->on_event(Event{Event::LoseFocus{}});
    m_hovered_elem = nullptr;
  }
  if(m_active_elem && elem->is_or_contains(m_active_elem)) m_active_elem = nullptr;
  if(m_text_focus_elem && elem->is_or_contains(m_text_focus_elem)) clear_text_focus();
  if(m_popup_elem && elem->is_or_contains(m_popup_elem)) close_popup();
}

void Base::set_popup_elem(Element* elem, Element* owner)
{
  if(m_popup_elem == elem && m_popup_owner == owner) return;
  Element* prev_popup = m_popup_elem;
  m_popup_elem = elem;
  m_popup_owner = owner;
  if(prev_popup) on_element_hidden(prev_popup);
}

void Base::update_hovered_element(Point pos)
{
  Element* hit = nullptr;
  if(m_popup_elem && m_popup_elem->visible()) hit = m_popup_elem->hit_test(pos);

  if(!hit)
  {
    for(auto it = m_layers.rbegin(); it != m_layers.rend(); ++it)
    {
      if(!it->root || !it->root->visible()) continue;
      hit = it->root->hit_test(pos);
      if(hit || it->blocks_input) break;
    }
  }

  if(hit == m_hovered_elem) return;

  if(m_hovered_elem) m_hovered_elem->on_event(Event{Event::LoseFocus{}});
  m_hovered_elem = hit;
  if(m_hovered_elem) m_hovered_elem->on_event(Event{Event::AcquireFocus{}});
}

void Base::set_text_focus(Element* elem)
{
  if(elem == m_text_focus_elem) return;

  if(m_text_focus_elem) m_text_focus_elem->on_event(Event{Event::LoseTextFocus{}});

  bool was_active = (m_text_focus_elem != nullptr);
  m_text_focus_elem = elem;
  bool is_active = (m_text_focus_elem != nullptr);

  if(!was_active && is_active)
    SDL_StartTextInput(m_instance->window());
  else if(was_active && !is_active)
    SDL_StopTextInput(m_instance->window());

  if(m_text_focus_elem) m_text_focus_elem->on_event(Event{Event::AcquireTextFocus{}});
}

bool Base::handle_event(const SDL_Event &ev)
{
  switch(ev.type)
  {
  case SDL_EVENT_WINDOW_RESIZED:
  case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
  case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: arrange(); return false;

  case SDL_EVENT_MOUSE_MOTION:
    {
      Point pos{ev.motion.x, ev.motion.y};
      update_hovered_element(pos);
      Element* target = m_active_elem ? m_active_elem : m_hovered_elem;
      if(target) return target->on_event(Event{Event::MouseMove{pos, {ev.motion.xrel, ev.motion.yrel}}});
      return false;
    }

  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    {
      Point pos{ev.button.x, ev.button.y};
      if(m_popup_elem && m_popup_elem->visible() && !m_popup_elem->hit_test(pos))
      {
        Element* prev_owner = m_popup_owner;
        close_popup();
        update_hovered_element(pos);
        if(m_hovered_elem == prev_owner) return true;
      }
      else
      {
        update_hovered_element(pos);
      }
      m_active_elem = m_hovered_elem;
      set_text_focus((m_hovered_elem && m_hovered_elem->wants_text_input()) ? m_hovered_elem : nullptr);
      if(m_active_elem) return m_active_elem->on_event(Event{Event::MouseButton{pos, ev.button.button, true, ev.button.clicks}});
      return false;
    }

  case SDL_EVENT_MOUSE_BUTTON_UP:
    {
      Point pos{ev.button.x, ev.button.y};
      Element* target = m_active_elem ? m_active_elem : m_hovered_elem;
      bool handled = false;
      if(target) handled = target->on_event(Event{Event::MouseButton{pos, ev.button.button, false, ev.button.clicks}});
      m_active_elem = nullptr;
      update_hovered_element(pos);
      return handled;
    }

  case SDL_EVENT_MOUSE_WHEEL:
    {
      Point pos{ev.wheel.mouse_x, ev.wheel.mouse_y};
      update_hovered_element(pos);
      Event scroll_ev{Event::Scroll{pos, {ev.wheel.x, ev.wheel.y}}};
      for(Element* e = m_hovered_elem; e; e = e->parent_element())
      {
        if(e->on_event(scroll_ev)) return true;
      }
      return false;
    }

  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_KEY_UP:
    {
      Element* target = m_text_focus_elem ? m_text_focus_elem : (m_active_elem ? m_active_elem : m_hovered_elem);
      if(target) return target->on_event(Event{Event::Key{ev.key.key, ev.key.mod, ev.type == SDL_EVENT_KEY_DOWN}});
      return false;
    }

  case SDL_EVENT_TEXT_INPUT:
    {
      if(m_text_focus_elem) return m_text_focus_elem->on_event(Event{Event::TextInput{ev.text.text}});
      return false;
    }

  default: return false;
  }
}

void Base::create_descriptor_set()
{
  std::uint32_t n_tex(m_textures.size() + m_fonts.size());

  if(n_tex == 0) return;

  std::array<VkDescriptorPoolSize, 2> sizes = {{
    {VK_DESCRIPTOR_TYPE_SAMPLER, 1},
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, Core::PipelineResource::c_variable_binding_max_size},
  }};

  VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, sizes.size(), sizes.data()};

  vk_check(vkCreateDescriptorPool(device(), &dpi, nullptr, &m_desc_pool));

  auto dsl = m_textured_pipe.descriptor_set_layout(0);
  VkDescriptorSetVariableDescriptorCountAllocateInfo vdcai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO, nullptr, 1, &n_tex};

  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, &vdcai, m_desc_pool, 1, &dsl};

  vk_check(vkAllocateDescriptorSets(device(), &ai, &m_tex_des_set));

  std::vector<VkDescriptorImageInfo> img_infos(n_tex);

  std::uint32_t index(0);
  std::transform(m_textures.begin(), m_textures.end(), img_infos.begin(), [&index](texture_container_t::value_type &tex) -> VkDescriptorImageInfo {
    tex.second.set_index = index++;
    return {VK_NULL_HANDLE, tex.second.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  });

  std::transform(m_fonts.begin(), m_fonts.end(), img_infos.begin() + m_textures.size(), [&index](font_container_t::value_type &font) -> VkDescriptorImageInfo {
    font.second.set_index = index++;
    return {VK_NULL_HANDLE, font.second.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  });

  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr,          m_tex_des_set, 1,      0, std::uint32_t(img_infos.size()),
                         VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,       img_infos.data(), nullptr,       nullptr};

  vkUpdateDescriptorSets(device(), 1, &w, 0, nullptr);
}

VkDeviceSize Base::load_textures(std::vector<StbiPtr> &textures)
{
  textures.reserve(m_textures.size());

  VkDeviceSize buffer_upl_size = 0;

  constexpr int chan = 4;
  constexpr VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;

  for(auto &[name, tex]: m_textures)
  {
    int channels;
    int w, h;
    StbiPtr p(stbi_load(name.c_str(), &w, &h, &channels, chan));
    if(!p) throw std::runtime_error(std::format("Could not load texture at path {}", name));

    textures.emplace_back(std::move(p));
    tex.w = w;
    tex.h = h;

    buffer_upl_size += tex.w * tex.h * chan;

    VkImageCreateInfo imnfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            nullptr,
                            0,
                            VK_IMAGE_TYPE_2D,
                            format,
                            {tex.w, tex.h, 1},
                            1,
                            1,
                            VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_TILING_OPTIMAL,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            VK_SHARING_MODE_EXCLUSIVE,
                            0,
                            nullptr,
                            VK_IMAGE_LAYOUT_UNDEFINED};

    vk_check(vkCreateImage(m_device, &imnfo, nullptr, &tex.img));

    tex.mem = m_instance->allocate_bind(tex.img, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkImageViewCreateInfo vnfo{
      VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, tex.img, VK_IMAGE_VIEW_TYPE_2D, tex.format, vkutil::components_id, vkutil::color_subres_plain};

    vk_check(vkCreateImageView(m_device, &vnfo, nullptr, &tex.view));
  }

  return buffer_upl_size;
}

void Base::write_texture_upload_commands(CommandBuffer &cmd_buffer, const std::vector<StbiPtr> &textures, char* dt, VkBuffer upl_buffer, VkDeviceSize ofs)
{
  dt += ofs;
  std::array<VkImageMemoryBarrier2, 2> imb{
    {{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT_KHR,
      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0, VK_NULL_HANDLE, vkutil::color_subres_plain},
     {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT_KHR, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, 0, 0, VK_NULL_HANDLE, vkutil::color_subres_plain}}};

  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, nullptr};

  constexpr uint32_t chan = 4;

  {
    auto mri = textures.begin();

    for(auto &[_, tex]: m_textures)
    {

      std::uint64_t size = tex.w * tex.h * chan;

      std::memcpy(dt, mri->get(), size);

      VkBufferImageCopy bic{ofs, tex.w, tex.h, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {tex.w, tex.h, 1}};

      dt += size;
      ofs += size;
      imb[0].image = imb[1].image = tex.img;

      di.pImageMemoryBarriers = &imb[0];
      cmd_buffer.cmd(vkCmdPipelineBarrier2, &di);

      cmd_buffer.cmd(vkCmdCopyBufferToImage, upl_buffer, tex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);

      di.pImageMemoryBarriers = &imb[1];
      cmd_buffer.cmd(vkCmdPipelineBarrier2, &di);

      mri++;
    }
  }
}

VkDeviceSize Base::load_font_bitmaps(std::vector<Base::font_bitmap_t> &bitmaps)
{
  bitmaps.reserve(m_fonts.size());
  VkDeviceSize size(0);

  constexpr VkFormat format = VK_FORMAT_R8_UNORM;

  for(auto &[name, font]: m_fonts)
  {
    Font f(name.c_str());
    auto bmp = f.render_char_atlas(font.glyphs);

    VkImageCreateInfo imnfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            nullptr,
                            0,
                            VK_IMAGE_TYPE_2D,
                            format,
                            {bmp.w(), bmp.h(), 1},
                            1,
                            1,
                            VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_TILING_OPTIMAL,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            VK_SHARING_MODE_EXCLUSIVE,
                            0,
                            nullptr,
                            VK_IMAGE_LAYOUT_UNDEFINED};

    vk_check(vkCreateImage(m_device, &imnfo, nullptr, &font.img));

    font.mem = m_instance->allocate_bind(font.img, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkImageViewCreateInfo vnfo{
      VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, font.img, VK_IMAGE_VIEW_TYPE_2D, format, vkutil::components_id, vkutil::color_subres_plain};

    vk_check(vkCreateImageView(m_device, &vnfo, nullptr, &font.view));

    size += bmp.w() * bmp.h();

    bitmaps.push_back(std::move(bmp));
  }

  return size;
}

void Base::write_font_upload_commands(CommandBuffer &cmd_buffer, const std::vector<Base::font_bitmap_t> &bitmaps, char* dt, VkBuffer upl_buffer, VkDeviceSize ofs)
{
  dt += ofs;

  std::array<VkImageMemoryBarrier2, 2> imb{
    {{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT_KHR,
      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0, VK_NULL_HANDLE, vkutil::color_subres_plain},
     {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT_KHR, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, 0, 0, VK_NULL_HANDLE, vkutil::color_subres_plain}}};

  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO, nullptr, 0, 0, nullptr, 0, nullptr, 1, nullptr};

  {
    auto mri = bitmaps.begin();

    for(auto &[_, font]: m_fonts)
    {
      std::uint64_t size = mri->w() * mri->h();

      std::memcpy(dt, mri->data(), size);

      VkBufferImageCopy bic{ofs, mri->w(), mri->h(), {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {mri->w(), mri->h(), 1}};

      dt += size;
      ofs += size;
      imb[0].image = imb[1].image = font.img;

      di.pImageMemoryBarriers = &imb[0];
      cmd_buffer.cmd(vkCmdPipelineBarrier2, &di);

      cmd_buffer.cmd(vkCmdCopyBufferToImage, upl_buffer, font.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);

      di.pImageMemoryBarriers = &imb[1];
      cmd_buffer.cmd(vkCmdPipelineBarrier2, &di);

      mri++;
    }
  }
}
