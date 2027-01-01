// Render thread only. The camera and the resource bundle are host-owned copies.
#ifdef __ANDROID__
#include "android/dispatch.h"
extern "C" {
#include "../nvn/vulkan/vk_driver.h"
}
// SDK symbols stay local. Only publish the same playback entry points as on Windows.
#pragma GCC visibility push(default)
#include "../mod_native_effects.h"
#pragma GCC visibility pop
VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE
#endif
#include <Effekseer.h>
#include <Effekseer/Material/Effekseer.CompiledMaterial.h>
#include <Effekseer/Material/Effekseer.MaterialFile.h>
#include "mailbox.inc"
#include <Vulkan/LLGI.GraphicsVulkan.h>
#include <EffekseerRendererLLGI/EffekseerRendererLLGI.RendererImplemented.h>
#include <EffekseerRendererLLGI/GraphicsDevice.h>
#include "scene_effects.h"
#include <EffekseerRendererVulkan.h>
#include <array>
extern "C" VkFramebuffer vk_framebuffer(VkRenderPass, const VkImageView *, uint32_t, uint32_t, uint32_t);
extern "C" void vk_queue_lock(void);
extern "C" void vk_queue_unlock(void);
#define EFK_REQUIRE(x)                                                                                         \
    do {                                                                                                       \
        if (!(x)) throw std::runtime_error(#x);                                                                \
    } while (0)
#define EFK_LOG(...)                                                                                           \
    do {                                                                                                       \
        std::fprintf(stderr, "[effekseer] " __VA_ARGS__);                                                      \
        std::fputc('\n', stderr);                                                                              \
        std::fflush(stderr);                                                                                   \
    } while (0)
namespace relink_efk {
#include "materials.inc"
namespace E = Effekseer;
namespace V = EffekseerRendererVulkan;
namespace R = EffekseerRenderer;
using Clock = std::chrono::steady_clock;
static double us(Clock::time_point a) {
    return std::chrono::duration<double, std::micro>(Clock::now() - a).count();
}
struct QueueLock {
    QueueLock() { vk_queue_lock(); }
    ~QueueLock() { vk_queue_unlock(); }
};
struct Reader final : E::FileReader {
    const Bytes &bytes;
    size_t pos{};
    explicit Reader(const Bytes &b) : bytes(b) {}
    size_t Read(void *ptr, size_t count) override {
        const auto n = std::min(count, bytes.size() - pos);
        if (n) {
            std::memcpy(ptr, bytes.data() + pos, n);
            pos += n;
        }
        return n;
    }
    void Seek(int offset) override { pos = std::min(size_t(std::max(offset, 0)), bytes.size()); }
    int GetPosition() const override { return int(pos); }
    size_t GetLength() const override { return bytes.size(); }
};
struct MemoryFS final : E::FileInterface {
    const Pack &pack;
    explicit MemoryFS(const Pack &p) : pack(p) {}
    E::FileReaderRef OpenRead(const char16_t *path) override {
        if (!path) return nullptr;
        std::string key;
        for (; *path; ++path) {
            if (*path > 127 || key.size() > 195) return nullptr;
            key.push_back(*path == '\\' ? '/' : static_cast<char>(*path));
        }
        if (key.rfind("./", 0) == 0) key.erase(0, 2);
        auto it = pack.files.find(key);
        if (it == pack.files.end()) {
            EFK_LOG("dependency not in pack %s", key.c_str());
            return nullptr;
        }
        return E::MakeRefPtr<Reader>(it->second);
    }
    E::FileWriterRef OpenWrite(const char16_t *) override { return nullptr; }
};
static VkRenderPass loadPass(const SceneEffectsTarget &t) {
    VkAttachmentDescription a[2]{};
    for (int i = 0; i < 2; i++) {
        a[i].format = i ? t.depth : t.color;
        a[i].samples = VkSampleCountFlagBits(t.samples);
        a[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a[i].stencilLoadOp = i ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a[i].stencilStoreOp = i ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a[i].initialLayout = a[i].finalLayout = t.samples > 1
                                                    ? (i ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                                         : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
                                                    : VK_IMAGE_LAYOUT_GENERAL;
    }
    VkAttachmentReference colorRef{0, a[0].initialLayout}, depthRef{1, a[1].initialLayout};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &colorRef;
    sp.pDepthStencilAttachment = &depthRef;
    // Match LLGI 1.80.8's two pairs of external dependencies. Host visibility is handled separately.
    VkSubpassDependency deps[4]{};
    for (int i = 0; i < 2; i++) {
        const VkPipelineStageFlags stage =
            i ? VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT
              : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkAccessFlags access =
            i ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
              : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[i * 2] = {VK_SUBPASS_EXTERNAL,
                       0,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       stage,
                       VK_ACCESS_SHADER_READ_BIT,
                       access,
                       VK_DEPENDENCY_BY_REGION_BIT};
        deps[i * 2 + 1] = {0,
                           VK_SUBPASS_EXTERNAL,
                           stage,
                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           access,
                           VK_ACCESS_SHADER_READ_BIT,
                           VK_DEPENDENCY_BY_REGION_BIT};
    }
    VkRenderPassCreateInfo c{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    c.attachmentCount = 2;
    c.pAttachments = a;
    c.subpassCount = 1;
    c.pSubpasses = &sp;
    c.dependencyCount = 4;
    c.pDependencies = deps;
    VkRenderPass rp{};
    EFK_REQUIRE(vkCreateRenderPass(t.dev, &c, nullptr, &rp) == VK_SUCCESS);
    return rp;
}
static void sync(VkCommandBuffer cmd, bool before) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    constexpr VkAccessFlags write =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr VkAccessFlags both =
        write | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    b.srcAccessMask = before ? VkAccessFlags(VK_ACCESS_MEMORY_WRITE_BIT) : write;
    b.dstAccessMask = before ? both : (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b,
                         0, nullptr, 0, nullptr);
}
#include "scene.inc"
#include "gpu.inc"
#include "demand.inc"
#include "cues.inc"
// In this LLGI version PiplineStateKey contains a raw Shader*.
// The loader owns those objects. Unload can run on full bank retirement
// or on single-group eviction, even while other materials remain live.
// LLGI command lists keep references to any pipelines already submitted.
struct ReleasingMaterials final : E::MaterialLoader {
    E::MaterialLoaderRef source;
    E::RefPtr<EffekseerRendererLLGI::RendererImplemented> owner;
    ReleasingMaterials(E::MaterialLoaderRef loader, R::RendererRef r)
        : source(std::move(loader)), owner(r.DownCast<EffekseerRendererLLGI::RendererImplemented>()) {
        EFK_REQUIRE(source && owner);
    }
    E::MaterialRef Load(const char16_t *path) override { return source->Load(path); }
    E::MaterialRef Load(const void *p, int32_t n, E::MaterialFileType type) override {
        return source->Load(p, n, type);
    }
    void Unload(E::MaterialRef data) override {
        if (data &&
            (data->UserPtr || data->ModelUserPtr || data->RefractionUserPtr || data->RefractionModelUserPtr)) {
            owner->ResetPiplineStates();
        }
        source->Unload(data);
    }
};
struct Stage {
    E::RefPtr<Demand> demand;
    E::RefPtr<R::SingleFrameMemoryPool> computePool;
    E::RefPtr<R::CommandList> computeList;
    bool computeCapable{};
    SceneCopies scene;
    ClockGPU gpu;
    unsigned sampling{};
    VkRenderPass single{}, multi{};
    void target(const SceneEffectsTarget &t) {
        EFK_REQUIRE((t.samples == 1 || t.samples == 4) && (!t.sources[0] || t.samples == 1 || t.resolve));
        if (sampling == t.samples) return;
        auto &rp = t.samples == 4 ? multi : single;
        if (!rp) rp = loadPass(t);
        pass = rp;
        LLGI::RenderPassPipelineStateKey key;
        key.RenderTargetFormats.resize(1);
        key.RenderTargetFormats.at(0) = LLGI::VulkanHelper::VkFormatToTextureFormat(t.color);
        key.DepthFormat = LLGI::VulkanHelper::VkFormatToTextureFormat(t.depth);
        key.SamplingCount = int(t.samples);
        auto impl = renderer.DownCast<EffekseerRendererLLGI::RendererImplemented>();
        impl->ChangeRenderPassPipelineState(key);
        sampling = t.samples;
        EFK_LOG("pipeline samples=%u views=%ux%u", sampling, t.w, t.h);
    }
    std::array<unsigned, F8_MAX_EFFECTS> inputs{};
    static constexpr unsigned slots = 4;
    VkDevice device{};
    VkFormat color{}, depth{};
    VkCommandPool uploads{};
    VkRenderPass pass{};
    E::Backend::GraphicsDeviceRef gd;
    R::RendererRef renderer;
    E::RefPtr<R::SingleFrameMemoryPool> pool;
    E::RefPtr<R::CommandList> list;
    E::ManagerRef mgr;
    std::array<E::EffectRef, F8_MAX_EFFECTS> effects;
    std::array<uint32_t, F8_MAX_EFFECTS> canonical{};
    static bool sameGroup(const Pack &pack, unsigned i, unsigned j) {
        const std::string a = "g" + std::to_string(i) + "/", b = "g" + std::to_string(j) + "/";
        if (pack.entry[i].substr(a.size()) != pack.entry[j].substr(b.size())) return false;
        size_t count = 0, other = 0;
        for (const auto &x : pack.files) {
            if (x.first.rfind(a, 0) == 0) {
                const auto it = pack.files.find(b + x.first.substr(a.size()));
                if (it == pack.files.end() || it->second != x.second) return false;
                ++count;
            }
            if (x.first.rfind(b, 0) == 0) ++other;
        }
        return count > 0 && count == other;
    }
    struct Run {
        uint32_t sent[4]{}, revision{};
        int handle{-1};
        uint64_t id{};
        bool tail{};
        float age{};
    };
    std::array<Run, F8_CAP> active;
    uint64_t lastUse[slots]{}, lastPresent = UINT64_MAX;
    unsigned slot{}, draws{}, skips{}, peak{}, plays{}, ended{}, rounds{}, high{}, primes{};
    double sum{}, maxUs{}, first{}, restMax{};
    float time{};
    bool timed{};
    void init(const SceneEffectsTarget &t) {
        auto start = Clock::now();
        EFK_LOG("target color=%d depth=%d samples=%u size=%ux%u seq=%llu", int(t.color), int(t.depth),
                t.samples, t.w, t.h, (unsigned long long)t.seq);
        EFK_REQUIRE(t.samples == 1 || t.samples == 4);
        EFK_REQUIRE(t.color == VK_FORMAT_R8G8B8A8_UNORM || t.color == VK_FORMAT_R8G8B8A8_SRGB ||
                    t.color == VK_FORMAT_R16G16B16A16_SFLOAT);
        EFK_REQUIRE(t.depth == VK_FORMAT_D32_SFLOAT_S8_UINT || t.depth == VK_FORMAT_D24_UNORM_S8_UINT ||
                    t.depth == VK_FORMAT_D32_SFLOAT);
#ifdef __ANDROID__
        // The selected mobile driver owns these handles. Never dlopen a second loader.
        EFK_REQUIRE(vk_driver_instance() && vk_driver_gipa() && t.dev && vkGetDeviceProcAddr);
        VULKAN_HPP_DEFAULT_DISPATCHER.init(vk_driver_instance(), vk_driver_gipa(), t.dev, vkGetDeviceProcAddr);
        EFK_REQUIRE(LLGI::vkFreeCommandBuffers && vkDestroyCommandPool && vkDestroyRenderPass && vkDestroyQueryPool);
#endif
        device = t.dev;
        color = t.color;
        depth = t.depth;
        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.queueFamilyIndex = t.family;
        ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        EFK_REQUIRE(vkCreateCommandPool(device, &ci, nullptr, &uploads) == VK_SUCCESS);
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(t.physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> q(count);
        vkGetPhysicalDeviceQueueFamilyProperties(t.physical, &count, q.data());
        EFK_REQUIRE(t.family < count);
        computeCapable = (q[t.family].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
        EFK_LOG("functional build computeCapable=%d dedicated=0 timer=off", int(computeCapable));
        V::RenderPassInformation info{};
        info.RenderTextureCount = 1;
        info.RenderTextureFormats[0] = color;
        info.DepthFormat = depth;
        gd = V::CreateGraphicsDevice(t.physical, t.dev, t.queue, uploads, slots);
        EFK_REQUIRE(gd);
        renderer = V::Create(gd, info, 2048);
        EFK_REQUIRE(renderer);
        target(t);
        EFK_LOG("device initUs=%.3f", us(start));
    }
    LLGI::Graphics *graphics() {
        return static_cast<LLGI::Graphics *>(
            static_cast<EffekseerRendererLLGI::Backend::GraphicsDevice *>(gd.Get())->GetGraphics());
    }
    void read(uint32_t k, bool arm) {
        auto &pack = mail().pack;
        const auto &raw = pack.files.at(pack.entry[k]);
        auto group = pack.entry[k].substr(0, pack.entry[k].find('/'));
        const std::u16string folder(group.begin(), group.end());
        demand->scan = {};
        demand->armed = arm;
        auto effect = E::Effect::Create(mgr, raw.data(), int(raw.size()), 1.0f, folder.c_str());
        EFK_REQUIRE(effect);
        EFK_REQUIRE(effect->GetVersion() == 1810);
        auto invalid = [&](int code, const char16_t *path) {
            EFK_REQUIRE(!arm);
            auto &m = mail();
            std::lock_guard<std::mutex> lock(m.mu);
            m.blocked[k] = code;
            EFK_LOG("isolated key=%u dependency=%s file=%s", k, code == 1 ? "wave" : "curve",
                    narrow19(path).c_str());
        };
        for (int i = 0; i < effect->GetWaveCount(); ++i)
            if (!effect->GetWave(i)) return invalid(1, effect->GetWavePath(i));
        for (int i = 0; i < effect->GetCurveCount(); ++i) {
            auto c = effect->GetCurve(i);
            if (!curveOK(c)) return invalid(2, effect->GetCurvePath(i));
        }
        EFK_LOG("dependency key=%u wave=%d curve=%d", k, effect->GetWaveCount(), effect->GetCurveCount());
        for (int i = 0; i < effect->GetColorImageCount(); i++)
            EFK_REQUIRE(effect->GetColorImage(i));
        inputs[k] = reads(effect->GetRoot());
        for (int i = 0; i < effect->GetMaterialCount(); ++i) {
            auto material = effect->GetMaterial(i);
            EFK_REQUIRE(material && material->UserPtr && material->ModelUserPtr);
            if (material->IsRefractionRequired) inputs[k] |= Background;
            EFK_LOG("custom key=%u index=%d vk=1 sprite=1 model=1", k, i);
        }
        for (int i = 0; i < effect->GetDistortionImageCount(); i++)
            EFK_REQUIRE(effect->GetDistortionImage(i));
        EFK_LOG("scene key=%u needs=%u distortionMaps=%d", k, inputs[k], effect->GetDistortionImageCount());
        for (int i = 0; i < effect->GetNormalImageCount(); i++)
            EFK_REQUIRE(effect->GetNormalImage(i));
        for (int i = 0; i < effect->GetModelCount(); i++)
            EFK_REQUIRE(effect->GetModel(i));
        EFK_LOG("asset key=%u file=%s maps=%d models=%d", k, pack.entry[k].c_str(),
                effect->GetColorImageCount(), effect->GetModelCount());

        demand->armed = false;
        const auto &plan = demand->scan;
        EFK_REQUIRE(!plan.bad && plan.modelEnd <= uint32_t(effect->GetModelCount()));
        if (!arm) {
            demand->plans[k] = plan;
            EFK_LOG("GPU plan key=%u nodes=%u trails=%u models=%u particles=%u points=%u", k, plan.nodes,
                    plan.trails, plan.models, plan.particles, plan.points);
        } else {
            EFK_REQUIRE(plan.same(demand->plans[k]));
            demand->ready[k] = true;
            ++demand->activated;
            EFK_LOG("GPU ready key=%u nodes=%u", k, plan.nodes);
        }
        effects[k] = std::move(effect);
    }
#include "hot.inc"
    void activateLocked(uint32_t k) {
        EFK_REQUIRE(computeCapable);
        if (!computePool) {
            using Pool = EffekseerRendererLLGI::SingleFrameMemoryPool;
            auto *base = static_cast<Pool *>(pool.Get());
            auto dedicated =
                LLGI::CreateSharedPtr(graphics()->CreateSingleFrameMemoryPool(8 * 1024 * 1024, 128));
            EFK_REQUIRE(dedicated);
            computePool = E::MakeRefPtr<Pool>(base->GetInternal(), std::move(dedicated));
            computeList = R::CreateCommandList(gd, computePool);
            EFK_REQUIRE(computeList);
            E::GpuParticleSystem::Settings limits{};
            limits.EmitterMaxCount = Demand::MaxEmitters;
            limits.ParticleMaxCount = Demand::MaxParticles;
            limits.TrailMaxCount = Demand::MaxTrails;
            demand->real = renderer->CreateGpuParticleFactory();
            EFK_REQUIRE(demand->real);
            auto system = renderer->CreateGpuParticleSystem(limits);
            EFK_REQUIRE(system);
            mgr->SetGpuParticleSystem(system);
            EFK_LOG("GPU lazy-start key=%u emitters=%u particles=%u trails=%u dedicated=1", k,
                    limits.EmitterMaxCount, limits.ParticleMaxCount, limits.TrailMaxCount);
        }
        read(k, true);
    }
    // Retain the existing MinGW export even when O2 inlines every call.
    [[gnu::used]] void activate(uint32_t k) {
        QueueLock lock;
        activateLocked(k);
    }
    bool prepare(const std::array<Slot, F8_CAP> &in) {
        uint32_t nodes = 0, particles = 0, points = 0;
        for (const auto &s : in)
            if (s.id && (!s.stop || demand->ready[canonical[s.key]])) {
                auto &p = demand->plans[s.key];
                nodes += p.nodes;
                particles += p.particles;
                points += p.points;
            }
        EFK_REQUIRE(nodes <= Demand::MaxEmitters && particles <= Demand::MaxParticles &&
                    points <= Demand::MaxTrails);
        for (const auto &s : in)
            if (s.id && !s.stop && demand->plans[s.key].nodes && !demand->ready[canonical[s.key]])
                activate(canonical[s.key]);
        return nodes != 0;
    }
    void load() {
        auto start = Clock::now();
        auto &m = mail();
        EFK_REQUIRE(!list && !pool);
        auto base = LLGI::CreateSharedPtr(graphics()->CreateSingleFrameMemoryPool(1024 * 1024 * 8, 128));
        EFK_REQUIRE(base);
        pool = E::MakeRefPtr<EffekseerRendererLLGI::SingleFrameMemoryPool>(base.get());
        list = R::CreateCommandList(gd, pool);
        EFK_REQUIRE(list);
        mgr = E::Manager::Create(512);
        EFK_REQUIRE(mgr);
        mgr->SetCoordinateSystem(E::CoordinateSystem::RH);
        mgr->SetSpriteRenderer(renderer->CreateSpriteRenderer());
        mgr->SetRingRenderer(renderer->CreateRingRenderer());
        mgr->SetRibbonRenderer(renderer->CreateRibbonRenderer());
        mgr->SetTrackRenderer(renderer->CreateTrackRenderer());
        mgr->SetModelRenderer(renderer->CreateModelRenderer());
        demand = E::MakeRefPtr<Demand>();
        mgr->SetGpuParticleFactory(demand);
        auto &pack = mail().pack;
        auto io = E::MakeRefPtr<MemoryFS>(pack);
        mgr->SetSoundLoader(E::MakeRefPtr<WaveLoader>(io));
        mgr->SetSoundPlayer(E::MakeRefPtr<Cues>());
        mgr->SetCurveLoader(E::MakeRefPtr<E::CurveLoader>(io));
        mgr->SetTextureLoader(renderer->CreateTextureLoader(io));
        mgr->SetModelLoader(renderer->CreateModelLoader(io));
        mgr->SetMaterialLoader(E::MakeRefPtr<ReleasingMaterials>(renderer->CreateMaterialLoader(io), renderer));
        unsigned shared = 0;
        for (uint32_t k = 0; k < pack.groups; k++) {
            canonical[k] = k;
            for (uint32_t j = 0; j < k; j++)
                if (effects[j] && sameGroup(pack, j, k)) {
                    canonical[k] = canonical[j];
                    break;
                }
            if (canonical[k] == k) {
                read(k, false);
                continue;
            }
            auto source = canonical[k];
            inputs[k] = inputs[source];
            demand->plans[k] = demand->plans[source];
            ++shared;
            EFK_LOG("cache alias key=%u source=%u", k, source);
        }
        EFK_LOG("cache groups=%u shared=%u unique=%u", pack.groups, shared, pack.groups - shared);
        EFK_REQUIRE(
            std::any_of(effects.begin(), effects.end(), [](const auto &e) { return e.Get() != nullptr; }));
        {
            std::lock_guard<std::mutex> lock(m.mu);
            m.compute = computeCapable;
            for (uint32_t k = 0; k < pack.groups; ++k)
                m.costs[k] = GpuCost::from(demand->plans[k]);
        }
        if (pack.warmMask) {
            // load() already owns the transfer queue mutex. Each alias resolves once.
            auto begin = Clock::now();
            uint32_t primed = 0;
            for (uint32_t k = 0; k < pack.groups && m.status.load() == F8_LOADING; ++k) {
                if (!(pack.warmMask & (1u << k)) || !computeCapable) continue;
                uint32_t source = canonical[k];
                if (!effects[source] || !demand->plans[source].nodes) continue;
                if (!demand->ready[source]) activateLocked(source);
                if (demand->ready[source]) primed |= 1u << k;
            }
            EFK_LOG("GPU requested=%u prepared=%u activated=%u setupUs=%.3f", pack.warmMask, primed,
                    demand->activated, us(begin));
        }
        ++rounds;
        timed = false;
        EFK_LOG("loaded bank=%u count=%u preloadUs=%.3f", rounds, pack.groups, us(start));
        int prev = F8_LOADING;
        m.status.compare_exchange_strong(prev, F8_PRIME);
    }
    int clear() {
        int free = 512;
        if (mgr) {
            mgr->StopAllEffects();
            for (int i = 0; i < 8; ++i)
                mgr->Update();
            free = mgr->GetRestInstancesCount();
        }
        for (auto &e : effects)
            e.Reset();
        mgr.Reset();
        if (demand)
            EFK_LOG("GPU release activated=%u dispatchFrames=%u dedicated=%d", demand->activated,
                    demand->dispatchFrames, int(!!computePool));
        externalUse = {};
        demand.Reset();
        computeList.Reset();
        computePool.Reset();
        active = {};
        inputs = {};
        time = 0;
        timed = false;
        return free;
    }
    void close() {
        if (renderer) renderer->SetCommandList(nullptr);
        int free = clear();
        list.Reset();
        pool.Reset();
        renderer.Reset();
        scene.close(device);
        gd.Reset();
        gpu.close(device);
        if (single) vkDestroyRenderPass(device, single, nullptr);
        if (multi) vkDestroyRenderPass(device, multi, nullptr);
        if (uploads) vkDestroyCommandPool(device, uploads, nullptr);
        EFK_LOG("teardown idle=1 free=%d rounds=%u primes=%u plays=%u ended=%u high=%u draws=%u peak=%u "
                "skips=%u firstUs=%.3f avgUs=%.3f restMaxUs=%.3f maxUs=%.3f",
                free, rounds, primes, plays, ended, high, draws, peak, skips, first, sum / std::max(1u, draws),
                restMax, maxUs);
    }
    void drain(uint64_t done) {
        auto last = *std::max_element(lastUse, lastUse + slots);
        if (last > done) return;
        QueueLock q;
        int free = clear();
        EFK_REQUIRE(free == 512);
        // Both scene and compute submissions have retired. Drop every slot's
        // recorded references, including textures from the clipped priming pass.
        // Shared device, immutable pipelines and scene snapshots stay device-owned.
        list.Reset();
        pool.Reset();
        auto &m = mail();
        std::lock_guard<std::mutex> lock(m.mu);
        unsigned unfinished = 0;
        for (auto &s : m.slots)
            unfinished += s.id != 0;
        EFK_LOG("cues posted=%u unread=%u lost=%u", m.posted, m.pending, m.lost);
        m.job = Incoming{};
        m.busy = false;
        m.external = {};
        m.costs = {};
        m.compute = false;
        m.pack = {};
        m.slots = {};
        m.valid = false;
        m.cues = {};
        m.head = m.pending = 0;
        m.clients = {};
        EFK_LOG("released bank=%u free=%d cancelled=%u last=%llu completed=%llu", rounds, free, unfinished,
                (unsigned long long)last, (unsigned long long)done);
        m.status = F8_EMPTY;
    }
    void update(const std::array<Slot, F8_CAP> &in, float dt) {
        for (unsigned i = 0; i < F8_CAP; i++) {
            auto &a = active[i];
            const auto &s = in[i];
            if (!s.id) continue;
            if (!a.id) a.id = s.id;
            EFK_REQUIRE(a.id == s.id);
            auto &h = a.handle;
            const auto &p = s.pose;
            if (s.stop) {
                if (h >= 0) mgr->StopEffect(h);
                continue;
            }
            if (h < 0) {
                h = mgr->Play(effects[canonical[s.key]], p.x, p.y, p.z);
                EFK_REQUIRE(h >= 0);
                ++plays;
                mgr->SetUserData(h, &a.id);
                mgr->SetRandomSeed(h, s.seed);
                EFK_LOG("play id=%llu key=%u slot=%u rgb=%u,%u,%u", (unsigned long long)s.id, s.key, i,
                        s.rgb[0], s.rgb[1], s.rgb[2]);
            }
            if (s.revision != a.revision) {
                for (int j = 0; j < 4; ++j) {
                    mgr->SetDynamicInput(h, j, s.inputs[j]);
                    EFK_REQUIRE(mgr->GetDynamicInput(h, j) == s.inputs[j]);
                }
                a.revision = s.revision;
                EFK_LOG("dynamic id=%llu rev=%u in0=%.3f in1=%.3f", (unsigned long long)a.id, a.revision,
                        s.inputs[0], s.inputs[1]);
            }
            if (!s.pause && !s.tail && p.speed > 0 && dt > 0)
                for (int j = 0; j < 4; ++j)
                    if (a.sent[j] < s.pending[j]) {
                        mgr->SendTrigger(h, j);
                        ++a.sent[j];
                        EFK_LOG("trigger id=%llu idx=%d accepted=%u age=%.2f", (unsigned long long)a.id, j,
                                a.sent[j], a.age);
                    }
            if (s.oriented) {
                E::Matrix43 transform{};
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        transform.Value[i][j] = s.axes[i][j] * p.scale;
                transform.Value[3][0] = p.x;
                transform.Value[3][1] = p.y;
                transform.Value[3][2] = p.z;
                mgr->SetMatrix(h, transform);
            } else {
                mgr->SetLocation(h, p.x, p.y, p.z);
                mgr->SetRotation(h, 0, p.yaw, 0);
                mgr->SetScale(h, p.scale, p.scale, p.scale);
            }
            mgr->SetAllColor(h, E::Color(s.rgb[0], s.rgb[1], s.rgb[2], uint8_t(255.f * p.gain + .5f)));
            mgr->SetSpeed(h, p.speed);
            mgr->SetPaused(h, s.pause);
            if (!a.tail && s.tail) {
                mgr->SetSpawnDisabled(h, true);
                EFK_REQUIRE(mgr->GetSpawnDisabled(h));
                mgr->StopRoot(h);
                a.tail = true;
                EFK_LOG("emission off id=%llu age=%.2f", (unsigned long long)a.id, a.age);
            }
            if (!s.pause) a.age += dt * p.speed;
        }
        mgr->Update(dt);
        unsigned count = 0;
        for (unsigned i = 0; i < F8_CAP; i++) {
            auto &a = active[i];
            const auto &s = in[i];
            if (!s.id) continue;
            const bool gone = s.stop || a.handle < 0 || !mgr->Exists(a.handle);
            if (gone) {
                if (a.handle >= 0) ++ended;
                EFK_LOG("retired id=%llu why=%s age=%.2f", (unsigned long long)a.id,
                        s.stop   ? "stop"
                        : a.tail ? "tail"
                                 : "natural",
                        a.age);
            } else
                ++count;
            auto &m = mail();
            std::lock_guard<std::mutex> lock(m.mu);
            if (m.slots[i].id == a.id) {
                if (gone)
                    m.slots[i] = {};
                else {
                    m.slots[i].started = true;
                    m.slots[i].age = a.age;
                }
            }
            if (gone) a = Run{};
        }
        high = std::max(high, count);
    }
    bool draw(const SceneEffectsTarget &t) {
        auto &m = mail();
        int state = m.status.load();
        gpu.collect(device, t.completed);
        if (state == F8_DRAIN) {
            drain(t.completed);
            return false;
        }
        if (lastPresent == t.present) return false;
        EFK_REQUIRE(t.dev == device && t.color == color && t.depth == depth);
        target(t);
        if (state == F8_LOADING) {
            QueueLock lock;
            load();
            return false;
        }
        if (state != F8_READY && state != F8_PRIME) return false;
        const bool warm = state == F8_PRIME;
        if (!warm) hot22(t.completed);
        std::array<Slot, F8_CAP> in;
        F8Frame f{};
        {
            std::lock_guard<std::mutex> lock(m.mu);
            if (!m.valid || state != m.status.load()) return false;
            f = m.camera;
            in = m.slots;
        }
        bool any = std::any_of(in.begin(), in.end(), [](const Slot &s) { return s.id != 0; });
        if (!warm && !any) {
            time = f.age;
            timed = true;
            return false;
        }
        if (t.completed < lastUse[slot]) {
            ++skips;
            return false;
        }
        const bool needCompute = !warm && prepare(in);
        lastPresent = t.present;
        auto start = Clock::now();
        E::Vector3D eye(f.eye[0], f.eye[1], f.eye[2]), up(f.up[0], f.up[1], f.up[2]);
        E::Vector3D aim(f.eye[0] + f.forward[0], f.eye[1] + f.forward[1], f.eye[2] + f.forward[2]);
        E::Matrix44 proj, cam;
        proj.PerspectiveFovRH(2.f * std::atan(1.f / f.sy), f.sy / f.sx, f.nearZ, f.farZ);
        cam.LookAtRH(eye, aim, up);
        renderer->SetCameraMatrix(cam);
        renderer->SetProjectionMatrix(proj);
        E::Manager::LayerParameter layer;
        layer.ViewerPosition = eye;
        mgr->SetLayerParameter(0, layer);
        float dt = timed ? std::min(6.f, std::max(0.f, f.age - time)) : 0.f;
        time = f.age;
        timed = true;
        if (warm) {
            for (uint32_t k = 0; k < m.pack.groups; ++k) {
                if (!effects[k] || demand->plans[k].nodes) continue;
                auto h = mgr->Play(effects[k], 0, 0, 0);
                EFK_REQUIRE(h >= 0);
                mgr->SetRandomSeed(h, 482);
            }
            for (int i = 0; i < 12; ++i)
                mgr->Update();
        } else
            update(in, dt);
        auto fb = vk_framebuffer(pass, t.views, 2, t.w, t.h);
        EFK_REQUIRE(fb);
        auto cmd = t.cmd;
        unsigned mask = 0;
        if (warm) {
            for (unsigned k = 0; k < m.pack.groups; k++)
                if (!demand->plans[k].nodes) mask |= inputs[k];
        } else {
            for (const auto &s : in)
                if (s.id) mask |= inputs.at(s.key);
        }
        int key = -1;
        if (!warm)
            for (const auto &s : in)
                if (s.id) key = key < 0 ? int(s.key) : 99;
        gpu.start(t, slot, key, mask);
        if (mask && t.samples > 1) {
            EFK_REQUIRE(t.resolve && t.resolve(mask));
        }
        scene.bind(slot, lastUse, mask, t, gd, renderer, proj);
        gpu.stamp(t, slot, 1);
        sync(cmd, true);
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = pass;
        bi.framebuffer = fb;
        bi.renderArea = {{0, 0}, {t.w, t.h}};
        auto &livePool = computePool ? computePool : pool;
        auto &liveList = computeList ? computeList : list;
        livePool->NewFrame();
        V::BeginCommandList(liveList, cmd);
        renderer->SetCommandList(liveList);
        if (needCompute) {
            ++demand->dispatchFrames;
            // The command list is shared with the scene. Dispatch only outside the render pass.
            VkMemoryBarrier dep{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            dep.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            dep.dstAccessMask =
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                                 &dep, 0, nullptr, 0, nullptr);
            auto *backend = static_cast<EffekseerRendererLLGI::Backend::GraphicsDevice *>(gd.Get());
            backend->BeginComputePass();
            mgr->Compute();
            backend->EndComputePass();
            dep.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, 0, 1, &dep, 0, nullptr, 0, nullptr);
        }
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        bool active = false;
        try {
            VkViewport vp{0, 0, float(t.w), float(t.h), 0, 1};
            VkRect2D sc{{0, 0}, {warm ? 0u : t.w, warm ? 0u : t.h}};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);
            renderer->SetTime(time / 60.f);
            renderer->ResetDrawCallCount();
            renderer->ResetDrawVertexCount();
            active = renderer->BeginRendering();
            EFK_REQUIRE(active);
            E::Manager::DrawParameter dp;
            dp.ZNear = 0;
            dp.ZFar = 1;
            dp.ViewProjectionMatrix = renderer->GetCameraProjectionMatrix();
            mgr->Draw(dp);
            EFK_REQUIRE(renderer->EndRendering());
            active = false;
        } catch (...) {
            vkCmdEndRenderPass(cmd);
            renderer->SetCommandList(nullptr);
            V::EndCommandList(liveList);
            sync(cmd, false);
            throw;
        }
        vkCmdEndRenderPass(cmd);
        renderer->SetCommandList(nullptr);
        V::EndCommandList(liveList);
        sync(cmd, false);
        gpu.stamp(t, slot, 2);
        lastUse[slot] = t.seq;
        for (const auto &s : in)
            if (s.id && s.key >= m.pack.groups) externalUse[s.key] = t.seq;
        unsigned n = unsigned(renderer->GetDrawVertexCount());
        auto elapsed = us(start);
        gpu.live[slot].cpu = elapsed;
        slot = (slot + 1) % slots;
        if (warm) {
            mgr->StopAllEffects();
            for (int i = 0; i < 8; i++)
                mgr->Update();
            EFK_REQUIRE(mgr->GetRestInstancesCount() == 512);
            ++primes;
            EFK_LOG("primed bank=%u renderer=EffekseerRendererVulkan vertices=%u recordUs=%.3f free=512",
                    rounds, n, elapsed);
            int prev = F8_PRIME;
            m.status.compare_exchange_strong(prev, F8_READY);
        } else {
            peak = std::max(peak, n);
            ++draws;
            if (draws == 1)
                first = elapsed;
            else
                restMax = std::max(restMax, elapsed);
            sum += elapsed;
            maxUs = std::max(maxUs, elapsed);
            if (draws == 1 || draws % 30 == 0)
                EFK_LOG("sample age=%.2f calls=%d vertices=%u free=%d recordUs=%.3f", time,
                        renderer->GetDrawCallCount(), n, mgr->GetRestInstancesCount(), elapsed);
        }
        return true;
    }
};
static Stage *current = nullptr;
} // namespace relink_efk
extern "C" int scene_effects_record(const SceneEffectsTarget *t) {
    using namespace relink_efk;
    if (!t || !scene_effects_pending()) return 0;
    try {
        if (!current) {
            if (fxlab8_status() == F8_DRAIN) {
                auto &m = mail();
                std::lock_guard<std::mutex> l(m.mu);
                m.job = Incoming{};
                m.busy = false;
                m.external = {};
                m.costs = {};
                m.compute = false;
                m.pack = {};
                m.slots = {};
                m.status = F8_EMPTY;
                return 0;
            }
            QueueLock guard;
            current = new Stage;
            current->init(*t);
            return 0;
        }
        return current->draw(*t) ? 1 : 0;
    } catch (const std::exception &e) {
        EFK_LOG("failed %s", e.what());
    } catch (...) {
        EFK_LOG("failed unknown");
    }
    mail().status.store(F8_FAIL);
    return -1;
}
// Called by the render owner after submission under vk_lock, outside the queue mutex.
// Menus need no 3D pass. Never query the GPU on the steady path.
extern "C" void scene_effects_submitted(uint64_t (*completed)(void)) {
    using namespace relink_efk;
    if (fxlab8_status() != F8_DRAIN || !completed) return;
    try {
        if (current) {
            const uint64_t done = completed();
            current->gpu.collect(current->device, done);
            current->drain(done);
        } else {
            auto &m = mail();
            std::lock_guard<std::mutex> l(m.mu);
            if (m.status != F8_DRAIN) return;
            m.job = Incoming{};
            m.busy = false;
            m.external = {};
            m.costs = {};
            m.compute = false;
            m.pack = {};
            m.slots = {};
            m.valid = false;
            m.cues = {};
            m.head = m.pending = 0;
            m.clients = {};
            m.status = F8_EMPTY;
        }
        if (fxlab8_status() == F8_EMPTY) EFK_LOG("post-submit release finished");
    } catch (const std::exception &e) {
        EFK_LOG("failed post-submit %s", e.what());
        mail().status = F8_FAIL;
    } catch (...) {
        EFK_LOG("failed post-submit");
        mail().status = F8_FAIL;
    }
}
extern "C" void scene_effects_idle(void) {
    using namespace relink_efk;
    try {
        if (current) {
            current->close();
            delete current;
            current = nullptr;
        }
        auto &m = mail();
        std::lock_guard<std::mutex> lock(m.mu);
        m.status = F8_FAIL;
        m.job = Incoming{};
        m.busy = false;
        m.external = {};
        m.costs = {};
        m.compute = false;
        m.pack = {};
        m.slots = {};
        m.cues = {};
        m.head = m.pending = 0;
        m.clients = {};
    } catch (...) {
        EFK_LOG("failed teardown");
    }
}
