// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_game_ui.h"

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>

namespace s6::pipe::game_ui {
namespace {

using namespace reshade::api;

// What a command list draws with. The game records several lists at the same time.
struct __declspec(uuid("6E0C7C57-3C1B-4E1B-9C6E-5B0F2C7F5A11")) ListState {
    bool blended = false;
    bool finalImage = false;
};

std::atomic<bool> g_hidden{ false };
std::atomic<uint32_t> g_width{ 0u };
std::atomic<uint32_t> g_height{ 0u };
std::atomic<format> g_format{ format::unknown };
std::shared_mutex g_blendedMutex;
std::unordered_set<uint64_t> g_blended; // pipelines that blend

// Null when nothing is hidden: these events come with each draw of the game.
ListState* StateOf(command_list* list) {
    return g_hidden.load(std::memory_order_relaxed) ? list->get_private_data<ListState>() : nullptr;
}

void OnInitList(command_list* list) { list->create_private_data<ListState>(); }
void OnDestroyList(command_list* list) { list->destroy_private_data<ListState>(); }

void OnResetList(command_list* list) {
    if (ListState* s = StateOf(list)) *s = {};
}

void OnInitPipeline(device*, pipeline_layout, uint32_t count, const pipeline_subobject* objects, pipeline p) {
    for (uint32_t i = 0; i < count; ++i) {
        if (objects[i].type == pipeline_subobject_type::blend_state && objects[i].data &&
            static_cast<const blend_desc*>(objects[i].data)->blend_enable[0]) {
            std::unique_lock lock(g_blendedMutex);
            g_blended.insert(p.handle);
        }
    }
}

void OnDestroyPipeline(device*, pipeline p) {
    std::unique_lock lock(g_blendedMutex);
    g_blended.erase(p.handle);
}

void OnBindPipeline(command_list* list, pipeline_stage stages, pipeline p) {
    ListState* s = StateOf(list);
    if (!s || (static_cast<uint32_t>(stages) & static_cast<uint32_t>(pipeline_stage::all_graphics)) == 0u) return;
    std::shared_lock lock(g_blendedMutex);
    s->blended = g_blended.contains(p.handle);
}

void SetTarget(command_list* list, resource_view view) {
    ListState* s = StateOf(list);
    if (!s) return;
    s->finalImage = false;
    if (view == 0u) return;
    device* dev = list->get_device();
    const resource target = dev->get_resource_from_view(view);
    if (target == 0u) return;
    const resource_desc d = dev->get_resource_desc(target);
    s->finalImage = d.texture.width == g_width.load(std::memory_order_relaxed) &&
                    d.texture.height == g_height.load(std::memory_order_relaxed) &&
                    format_to_typeless(d.texture.format) == g_format.load(std::memory_order_relaxed);
}

void OnBindTargets(command_list* list, uint32_t count, const resource_view* rtvs, resource_view) {
    SetTarget(list, count > 0u ? rtvs[0] : resource_view{ 0u });
}

bool OnBeginPass(command_list* list, uint32_t count, const render_pass_render_target_desc* rts,
                 const render_pass_depth_stencil_desc*, render_pass_flags) {
    SetTarget(list, count > 0u ? rts[0].view : resource_view{ 0u });
    return false;
}

// The game draws its interface in a layer of its own, then puts this layer over the finished image with one triangle.
// true = leave this triangle out.
bool OnDraw(command_list* list, uint32_t vertices, uint32_t, uint32_t, uint32_t) {
    const ListState* s = StateOf(list);
    return s && vertices == 3u && s->blended && s->finalImage;
}

} // namespace

void SetHidden(bool hidden, const resource_desc& finalImage) noexcept {
    g_width.store(finalImage.texture.width, std::memory_order_relaxed);
    g_height.store(finalImage.texture.height, std::memory_order_relaxed);
    g_format.store(format_to_typeless(finalImage.texture.format), std::memory_order_relaxed);
    g_hidden.store(hidden, std::memory_order_relaxed);
}

void Register() {
    using reshade::addon_event;
    reshade::register_event<addon_event::init_command_list>(&OnInitList);
    reshade::register_event<addon_event::destroy_command_list>(&OnDestroyList);
    reshade::register_event<addon_event::reset_command_list>(&OnResetList);
    reshade::register_event<addon_event::init_pipeline>(&OnInitPipeline);
    reshade::register_event<addon_event::destroy_pipeline>(&OnDestroyPipeline);
    reshade::register_event<addon_event::bind_pipeline>(&OnBindPipeline);
    reshade::register_event<addon_event::bind_render_targets_and_depth_stencil>(&OnBindTargets);
    reshade::register_event<addon_event::begin_render_pass>(&OnBeginPass);
    reshade::register_event<addon_event::draw>(&OnDraw);
}

void Unregister() {
    using reshade::addon_event;
    reshade::unregister_event<addon_event::draw>(&OnDraw);
    reshade::unregister_event<addon_event::begin_render_pass>(&OnBeginPass);
    reshade::unregister_event<addon_event::bind_render_targets_and_depth_stencil>(&OnBindTargets);
    reshade::unregister_event<addon_event::bind_pipeline>(&OnBindPipeline);
    reshade::unregister_event<addon_event::destroy_pipeline>(&OnDestroyPipeline);
    reshade::unregister_event<addon_event::init_pipeline>(&OnInitPipeline);
    reshade::unregister_event<addon_event::reset_command_list>(&OnResetList);
    reshade::unregister_event<addon_event::destroy_command_list>(&OnDestroyList);
    reshade::unregister_event<addon_event::init_command_list>(&OnInitList);
}

} // namespace s6::pipe::game_ui
