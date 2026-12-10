// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <thread>
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include "video_core/host_shaders/fg_interp_comp.h"
#include "video_core/host_shaders/fg_motion_comp.h"
#include "video_core/renderer_vulkan/host_passes/fg_governor.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Gow3FG {
using namespace Vulkan;
using Clock = std::chrono::steady_clock;
using Type = vk::DescriptorType;
constexpr auto Tex = Type::eCombinedImageSampler, Img = Type::eStorageImage, Buf = Type::eStorageBuffer;

struct Pass {
    struct Pipe { vk::UniqueDescriptorSetLayout set; vk::UniquePipelineLayout layout; vk::UniquePipeline pipe; };
    struct Image { VideoCore::UniqueImage img; vk::UniqueImageView view; };
    const Instance& instance; vk::Device dev;
    Pipe motion, interp; Image hist[2], mv[2], out;
    vk::UniqueSampler sampler; vk::UniqueFence fence;
    VkBuffer stats{}; VmaAllocation stats_mem{}; u32* bad{};
    fg::Governor gov; const char* logged = "";
    u32 w = 0, h = 0, mw = 0, mh = 0, cur = 0; int block = 0;
    bool have_prev = false; float bad_ratio = 0; double interval = 0;
    Clock::time_point last{}, shown{}; Frame frame_out{};

    template <class Code>
    Pipe MakePipe(const Code& spv, std::array<Type, 5> types, u32 push) {
        std::array<vk::DescriptorSetLayoutBinding, 5> b;
        for (u32 i = 0; i < 5; ++i) b[i] = {i, types[i], 1, vk::ShaderStageFlagBits::eCompute};
        Pipe p;
        p.set = Check<"fg set">(dev.createDescriptorSetLayoutUnique(
            {vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptor, 5, b.data()}));
        const vk::PushConstantRange range{vk::ShaderStageFlagBits::eCompute, 0, push};
        p.layout = Check<"fg layout">(dev.createPipelineLayoutUnique({{}, 1, &*p.set, 1, &range}));
        const auto module = CompileSPV(spv, dev);
        p.pipe = Check<"fg pipeline">(dev.createComputePipelineUnique(
            {}, {{}, {{}, vk::ShaderStageFlagBits::eCompute, module, "main"}, *p.layout}));
        dev.destroyShaderModule(module);
        return p;
    }

    explicit Pass(const Instance& i) : instance{i}, dev{i.GetDevice()} {
        motion = MakePipe(FG_MOTION_COMP, {Tex, Tex, Img, Tex, Buf}, 20);
        interp = MakePipe(FG_INTERP_COMP, {Tex, Tex, Tex, Img, Buf}, 20);
        vk::SamplerCreateInfo s{};
        s.magFilter = s.minFilter = vk::Filter::eLinear;
        s.mipmapMode = vk::SamplerMipmapMode::eLinear;
        s.addressModeU = s.addressModeV = vk::SamplerAddressMode::eClampToEdge;
        s.maxLod = VK_LOD_CLAMP_NONE;
        sampler = Check<"fg sampler">(dev.createSamplerUnique(s));
        fence = Check<"fg fence">(dev.createFenceUnique({vk::FenceCreateFlagBits::eSignaled}));
        const VkBufferCreateInfo bi{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 4,
            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        VmaAllocationCreateInfo ai{};
        ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VmaAllocationInfo info{};
        ASSERT(vmaCreateBuffer(instance.GetAllocator(), &bi, &ai, &stats, &stats_mem, &info) == VK_SUCCESS);
        bad = static_cast<u32*>(info.pMappedData);
    }
    ~Pass() { vmaDestroyBuffer(instance.GetAllocator(), stats, stats_mem); }

    static int Thermal() {
#ifndef _WIN32
        static void* lib = dlopen("libandroid.so", RTLD_NOW);
        static auto get = lib ? reinterpret_cast<int (*)(void*)>(dlsym(lib, "AThermal_getCurrentThermalStatus")) : nullptr;
        static auto acquire = lib ? reinterpret_cast<void* (*)()>(dlsym(lib, "AThermal_acquireManager")) : nullptr;
        static void* manager = acquire ? acquire() : nullptr;
        if (manager && get) return get(manager);
#endif
        return 0;
    }

    void Make(Image& im, vk::CommandBuffer cb, vk::Format fmt, u32 x, u32 y, u32 levels) {
        im.view.reset();
        im.img = VideoCore::UniqueImage(dev, instance.GetAllocator());
        vk::ImageCreateInfo ci{};
        ci.imageType = vk::ImageType::e2D; ci.format = fmt; ci.extent = vk::Extent3D{x, y, 1};
        ci.mipLevels = levels; ci.arrayLayers = 1;
        ci.usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage |
                   vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
        im.img.Create(ci);
        const vk::ImageSubresourceRange range{vk::ImageAspectFlagBits::eColor, 0, levels, 0, 1};
        im.view = Check<"fg view">(dev.createImageViewUnique({{}, im.img, vk::ImageViewType::e2D, fmt, {}, range}));
        vk::ImageMemoryBarrier b{};
        b.newLayout = vk::ImageLayout::eGeneral; b.image = im.img; b.subresourceRange = range;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eAllCommands, {}, {}, {}, b);
        cb.clearColorImage(im.img, vk::ImageLayout::eGeneral, vk::ClearColorValue{}, range);
    }

    static void Sync(vk::CommandBuffer cb) {
        const vk::MemoryBarrier b{vk::AccessFlagBits::eMemoryWrite,
                                  vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite};
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eAllCommands, {}, b, {}, {});
    }

    template <class Push>
    void Run(vk::CommandBuffer cb, const Pipe& p, std::array<Image*, 4> im, u32 storage, const Push& pc,
             u32 x, u32 y) {
        std::array<vk::DescriptorImageInfo, 4> ii;
        std::array<vk::WriteDescriptorSet, 5> wr;
        const vk::DescriptorBufferInfo bi{stats, 0, 4};
        u32 n = 0;
        for (u32 slot = 0; slot < 4; ++slot) {
            // binding 4 is always the buffer; images fill bindings 0..3.
            ii[n] = {*sampler, *im[slot]->view, vk::ImageLayout::eGeneral};
            wr[n] = {{}, slot, 0, 1, slot == storage ? Img : Tex, &ii[n]};
            ++n;
        }
        wr[4] = {{}, 4, 0, 1, Buf, nullptr, &bi};
        cb.bindPipeline(vk::PipelineBindPoint::eCompute, *p.pipe);
        cb.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, *p.layout, 0, wr);
        cb.pushConstants(*p.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(pc), &pc);
        cb.dispatch((x + 7) / 8, (y + 7) / 8, 1);
        Sync(cb);
    }

    // Returns the in-between frame to show before `real`, or nullptr.
    Frame* Generate(Frame* real, Scheduler& scheduler, bool enabled) {
        const auto now = Clock::now();
        interval = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        const bool wanted = enabled && !real->is_hdr;
        if (!wanted) { have_prev = false; gov = {}; return nullptr; }
        const bool gen = gov.update(interval, Thermal(), bad_ratio);
        if (logged != gov.reason) {
            logged = gov.reason;
            LOG_INFO(Render_Vulkan, "FG: {} | base {:.1f} ms | atual {:.1f} ms", logged, gov.base, interval);
        }
        if (!gen) { have_prev = false; bad_ratio = 0; return nullptr; }
        (void)dev.waitForFences(*fence, true, ~0ULL);
        const auto q = fg::params(gov.quality(Thermal()));
        const auto cb = scheduler.CommandBuffer();
        using F = vk::Format;
        if (real->width != w || real->height != h || q.blockPx != block) {
            w = real->width; h = real->height; block = q.blockPx;
            mw = (w + block - 1) / block; mh = (h + block - 1) / block;
            for (auto& im : hist) Make(im, cb, F::eR8G8B8A8Unorm, w, h, 5);
            for (auto& im : mv) Make(im, cb, F::eR16G16B16A16Sfloat, mw, mh, 1);
            Make(out, cb, F::eR8G8B8A8Unorm, w, h, 1);
            have_prev = false;
        }
        cur ^= 1;
        Sync(cb);
        const auto blit = [&](vk::Image src, u32 sl, vk::Image dst, u32 dl) {
            vk::ImageBlit r{};
            r.srcSubresource = {vk::ImageAspectFlagBits::eColor, sl, 0, 1};
            r.dstSubresource = {vk::ImageAspectFlagBits::eColor, dl, 0, 1};
            r.srcOffsets[1] = vk::Offset3D{s32(std::max(w >> sl, 1u)), s32(std::max(h >> sl, 1u)), 1};
            r.dstOffsets[1] = vk::Offset3D{s32(std::max(w >> dl, 1u)), s32(std::max(h >> dl, 1u)), 1};
            cb.blitImage(src, vk::ImageLayout::eGeneral, dst, vk::ImageLayout::eGeneral, r, vk::Filter::eLinear);
            Sync(cb);
        };
        blit(real->image, 0, hist[cur].img, 0);
        for (u32 l = 1; l < 5; ++l) blit(hist[cur].img, l - 1, hist[cur].img, l);
        const bool ready = have_prev;
        if (ready) {
            cb.fillBuffer(stats, 0, 4, 0);
            Sync(cb);
            struct { float ix, iy; int block, lod; float cost; } m{1.f / w, 1.f / h, block, q.topLod, .12f};
            struct { float ix, iy, t, cut; int block; } n{1.f / w, 1.f / h, .5f, .4f, block};
            Run(cb, motion, {&hist[cur ^ 1], &hist[cur], &mv[cur], &mv[cur ^ 1]}, 2, m, mw, mh);
            Run(cb, interp, {&hist[cur ^ 1], &hist[cur], &mv[cur], &out}, 3, n, w, h);
        }
        SubmitInfo info{};
        info.AddWait(real->ready_semaphore, real->ready_tick);
        const u64 tick = scheduler.CurrentTick();
        scheduler.Flush(info);
        scheduler.Wait(tick);
        have_prev = true;
        if (!ready) return nullptr;
        bad_ratio = float(*bad) / float(mw * mh);
        frame_out = *real;
        frame_out.image = out.img;
        frame_out.image_view = *out.view;
        frame_out.present_done = *fence;
        shown = Clock::now();
        return &frame_out;
    }

    // Holds the real frame back by half an interval so both are evenly spaced.
    void Pace() const {
        std::this_thread::sleep_until(Clock::now() + std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double, std::milli>(std::min(interval * .5, 33.0))));
    }
};
} // namespace Gow3FG
