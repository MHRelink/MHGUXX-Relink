#include "api.h"
#include "../effects_owner.h"
#include "gpu_budget.h"
#include <array>
#include <atomic>
#include <mutex>
#include <memory>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>
#include <unordered_map>
#include <stdexcept>
#include <cstdio>
#include <cstdint>
#include <chrono>
namespace relink_efk {
using Bytes = std::vector<uint8_t>;
struct Pack {
    std::array<std::string, F8_MAX_EFFECTS> entry;
    std::unordered_map<std::string, Bytes> files;
    uint32_t groups{}, warmMask{};
};
static bool materialPairs(const Pack &);
struct Slot {
    float axes[3][3]{};
    bool oriented{};
    uint8_t rgb[3]{255, 255, 255};
    uint64_t owner{};
    float inputs[4]{};
    uint32_t revision{}, pending[4]{};
    uint64_t id{};
    uint32_t key{}, seed{};
    F8Pose pose{};
    bool pause{}, tail{}, stop{}, started{};
    float age{};
};
struct EventQueue {
    std::array<F19Cue, 64> cues{};
    unsigned head{}, pending{}, posted{}, lost{};
};
struct Incoming {
    Pack pack;
    uint64_t ticket{}, owner{};
    uint32_t port{};
    size_t bytes{};
};
struct Resident {
    uint64_t ticket{}, owner{};
    size_t bytes{}, files{};
};
struct Client : EventQueue {
    uint64_t ticket{};
    uint32_t port{}, destination{};
    int answer{};

    uint64_t token{};
    void *tag{}; // opaque host tag captured at open() (native mod running on this thread, or NULL)
    std::array<uint32_t, F8_MAX_EFFECTS> routes{};
};
struct Mail : EventQueue {
    std::mutex mu;
    std::atomic<int> status{F8_EMPTY};
    Pack pack;
    Incoming job{};
    bool busy{};
    uint64_t sequence{1};
    std::array<Resident, F8_MAX_EFFECTS> external{};
    size_t bankBytes{}, bankFiles{};
    F8Frame camera{};
    bool valid{};
    std::array<Slot, F8_CAP> slots{};
    std::array<GpuCost, F8_MAX_EFFECTS> costs{};
    bool compute{};
    uint64_t rejected{};
    std::array<int, F8_MAX_EFFECTS> blocked{};
    uint64_t nextOwner{1};
    std::array<Client, 8> clients{};
    uint64_t next{1};
};
static Mail &mail() {
    static Mail *m = new Mail;
    return *m;
}
static Client *client(Mail &m, uint64_t token) {
    if (token)
        for (auto &c : m.clients)
            if (c.token == token) return &c;
    return nullptr;
}
static EventQueue *events(Mail &m, uint64_t token) {
    return token ? static_cast<EventQueue *>(client(m, token)) : static_cast<EventQueue *>(&m);
}
static bool validName(const std::string &n) {
    if (n.empty() || n.size() > 191 || n[0] == '/' || n[0] == '.' || n.back() == '/' ||
        n.find("..") != n.npos || n.find("/.") != n.npos || n.find("//") != n.npos)
        return false;
    for (unsigned char c : n)
        if (!(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') && c != '_' &&
            c != '-' && c != '/' && c != '.')
            return false;
    return true;
}
static bool efke(const Bytes &b) {
    if (b.size() < 24 || memcmp(b.data(), "EFKE", 4)) return false;
    size_t i = 8;
    unsigned bins = 0;
    while (i + 8 <= b.size()) {
        uint32_t n = 0;
        memcpy(&n, &b[i + 4], 4);
        if (n > b.size() - i - 8) return false;
        if (!memcmp(b.data() + i, "BIN_", 4)) {
            if (n < 16 || memcmp(b.data() + i + 8, "SKFE", 4)) return false;
            uint32_t ver;
            memcpy(&ver, b.data() + i + 12, 4);
            if (ver != 1810) return false;
            ++bins;
        }
        i += 8 + n;
    }
    return i == b.size() && bins == 1;
}

static bool validView(const F8Frame &f) {
    if (f.bytes != sizeof(f) || !(f.age >= 0 && f.age < 1.e7f)) return false;
    if (!(f.nearZ > .000001f && f.farZ > f.nearZ && f.farZ < 1.e8f && f.sx > .001f && f.sx < 256 &&
          f.sy > .001f && f.sy < 256))
        return false;
    float up = 0, forward = 0, dot = 0;
    for (int i = 0; i < 3; i++) {
        if (!(std::abs(f.eye[i]) < 1.e6f)) return false;
        up += f.up[i] * f.up[i];
        forward += f.forward[i] * f.forward[i];
        dot += f.up[i] * f.forward[i];
    }
    return std::abs(up - 1) < .002f && std::abs(forward - 1) < .002f && std::abs(dot) < .002f;
}
static bool validPose(const F8Pose &p) {
    return std::abs(p.x) < 1.e6f && std::abs(p.y) < 1.e6f && std::abs(p.z) < 1.e6f && std::abs(p.yaw) < 1.e5f &&
           p.scale > 0 && p.scale <= 256 && p.gain >= 0 && p.gain <= 1 && p.speed >= 0 && p.speed <= 8;
}
static Slot *find(Mail &m, uint64_t id) {
    if (id)
        for (auto &slot : m.slots)
            if (slot.id == id) return &slot;
    return nullptr;
}
} // namespace relink_efk
namespace relink_efk {
static int validateFiles(const F8Asset *items, uint32_t count, Pack &bank, size_t &total) {
    if (!items || !count || count > F8_MAX_ASSETS) return -1;
    for (uint32_t i = 0; i < count; i++) {
        auto &a = items[i];
        if (a.group >= F8_MAX_EFFECTS || a.root > 1 || !a.name || !a.data || !a.bytes ||
            a.bytes > 4u * 1024 * 1024 || strnlen(a.name, 192) == 192)
            return -2;
        std::string name(a.name);
        if (!validName(name) || (total += a.bytes) > 16u * 1024 * 1024) return -3;
        auto path = "g" + std::to_string(a.group) + "/" + name;
        if (bank.files.count(path)) return -3;
        auto &b = bank.files[path];
        b.assign(a.data, a.data + a.bytes);
        if (a.root) {
            if (!bank.entry[a.group].empty() || name.size() < 8 || name.substr(name.size() - 7) != ".efkefc" ||
                !efke(b))
                return -4;
            bank.entry[a.group] = path;
        }
        bank.groups = std::max(bank.groups, a.group + 1);
    }
    for (uint32_t i = 0; i < bank.groups; ++i)
        if (bank.entry[i].empty()) return -4;
    if (!materialPairs(bank)) return -7;
    return 0;
}
} // namespace relink_efk
extern "C" int fxlab67_bank(const F8Asset *items, uint32_t count, uint32_t gpuMask) {
    using namespace relink_efk;
    if (!items || !count || count > F8_MAX_ASSETS) return -1;
    try {
        Pack bank;
        size_t total = 0;
        int error = validateFiles(items, count, bank, total);
        if (error) return error;
        if (gpuMask >> bank.groups) return -7;
        bank.warmMask = gpuMask;
        auto &m = mail();
        std::lock_guard<std::mutex> lock(m.mu);
        if (m.status != F8_EMPTY) return -5;
        m.costs = {};
        m.compute = false;
        m.rejected = 0;
        m.clients = {};
        m.blocked = {};
        m.cues = {};
        m.head = m.pending = m.posted = m.lost = 0;
        m.bankBytes = total;
        m.bankFiles = count;
        m.job = Incoming{};
        m.busy = false;
        m.external = {};
        m.pack = std::move(bank);
        m.valid = false;
        m.camera = {};
        m.slots = {};
        m.status = F8_LOADING;
        return 0;
    } catch (...) {
        return -6;
    }
}
extern "C" int fxlab8_bank(const F8Asset *items, uint32_t count) {
    return fxlab67_bank(items, count, 0);
}
extern "C" int fxlab8_status(void) {
    return relink_efk::mail().status.load(std::memory_order_acquire);
}
extern "C" int fxlab8_tick(const F8Frame *camera) {
    using namespace relink_efk;
    if (!camera || !validView(*camera)) return -1;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    int s = m.status.load();
    if (s != F8_LOADING && s != F8_PRIME && s != F8_READY) return -2;
    if (m.valid && m.camera.age > camera->age) return -3;
    m.camera = *camera;
    m.valid = true;
    return 0;
}
static bool finiteInputs20(const float *p) {
    if (!p) return false;
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(p[i]) || std::abs(p[i]) > 1.e5f) return false;
    return true;
}
extern "C" uint64_t fxlab8_play(uint32_t key, uint32_t seed, const F8Pose *pose) {
    return fxlab20_play(key, seed, pose, nullptr);
}
static uint64_t scoped_play(uint64_t owner, uint32_t key, uint32_t seed, const F8Pose *pose,
                            const float *inputs, const F25Tint *tint = nullptr) {
    if (tint && (tint->bytes != sizeof(*tint) || !(tint->r >= 0 && tint->r <= 1 && tint->g >= 0 &&
                                                   tint->g <= 1 && tint->b >= 0 && tint->b <= 1)))
        return 0;
    if (inputs && !finiteInputs20(inputs)) return 0;
    using namespace relink_efk;
    if (!pose || !validPose(*pose)) return 0;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    if (owner) {
        auto *c = client(m, owner);
        if (!c || key >= F8_MAX_EFFECTS) return 0;
        key = c->routes[key];
    }
    if (m.status != F8_READY || key >= F8_MAX_EFFECTS || m.blocked[key] || !m.next) return 0;
    if (key >= m.pack.groups && (!owner || m.external[key].owner != owner)) return 0;
    if (!gpuFits(m.compute, m.costs, m.slots, key)) {
        // Report the first occurrence and powers of two. Do not flood the render log.
        const auto n = ++m.rejected;
        if (n && !(n & (n - 1)))
            std::fprintf(stderr, "[FX54] reject key=%u reason=%s count=%llu\n", key,
                         m.compute ? "gpu-budget" : "no-compute", (unsigned long long)n);
        return 0;
    }
    for (auto &s : m.slots)
        if (!s.id) {
            s = Slot{};
            s.owner = owner;
            s.id = m.next++;
            s.key = key;
            s.seed = seed;
            s.pose = *pose;
            if (tint) {
                s.rgb[0] = uint8_t(tint->r * 255.f + .5f);
                s.rgb[1] = uint8_t(tint->g * 255.f + .5f);
                s.rgb[2] = uint8_t(tint->b * 255.f + .5f);
            }
            if (inputs) {
                std::copy_n(inputs, 4, s.inputs);
                s.revision = 1;
            }
            return s.id;
        }
    return 0;
}
extern "C" uint64_t fxlab20_play(uint32_t key, uint32_t seed, const F8Pose *pose, const float *inputs) {
    return scoped_play(0, key, seed, pose, inputs);
}
static int scoped_poll(uint64_t owner, uint64_t id, F8Query *out) {
    using namespace relink_efk;
    if (!out) return -1;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto s = find(m, id);
    if (!s || s->owner != owner || (owner && !relink_efk::client(m, owner))) return -2;
    *out = {s->id, s->key, s->started, s->pause, s->tail, s->stop, s->age};
    return 0;
}
extern "C" int fxlab8_poll(uint64_t id, F8Query *out) {
    return scoped_poll(0, id, out);
}
static int scoped_edit(uint64_t owner, uint64_t id, uint32_t op, const F8Pose *pose) {
    using namespace relink_efk;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto s = find(m, id);
    if (!s || s->owner != owner || (owner && !relink_efk::client(m, owner)) || s->stop || m.status != F8_READY)
        return -2;
    switch (op) {
    case F8_MOVE:
        if (!pose || !validPose(*pose)) return -1;
        s->pose = *pose;
        s->oriented = false;
        break;
    case F8_PAUSE:
        s->pause = true;
        break;
    case F8_RESUME:
        s->pause = false;
        break;
    case F8_TAIL:
        s->tail = true;
        break;
    case F8_STOP:
        s->stop = true;
        break;
    default:
        return -1;
    }
    return 0;
}
extern "C" int fxlab8_edit(uint64_t id, uint32_t op, const F8Pose *pose) {
    return scoped_edit(0, id, op, pose);
}
extern "C" int fxlab8_release(void) {
    using namespace relink_efk;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    if (m.status == F8_EMPTY) return -1;
    if (m.status == F8_READY)
        for (const auto &c : m.clients)
            if (c.token) return -4;
    // The render owner keeps SDK objects until the last command submission completes.
    m.status = F8_DRAIN;
    return 0;
}
extern "C" int scene_effects_pending(void) {
    int s = fxlab8_status();
    return s > 0;
}

extern "C" int fxlab19_dependency(uint32_t key) {
    auto &m = relink_efk::mail();
    std::lock_guard<std::mutex> lock(m.mu);
    return m.status == F8_READY && key < m.pack.groups ? m.blocked[key] : -1;
}
static int scoped_cue(uint64_t owner, F19Cue *out) {
    if (!out || out->bytes != sizeof(*out)) return -1;
    auto &m = relink_efk::mail();
    std::lock_guard<std::mutex> lock(m.mu);
    if (m.status != F8_READY) return -2;
    auto *q = relink_efk::events(m, owner);
    if (!q) return -2;
    if (!q->pending) return 0;
    *out = q->cues[q->head];
    q->cues[q->head] = {};
    q->head = (q->head + 1) % q->cues.size();
    --q->pending;
    return 1;
}
extern "C" int fxlab19_cue(F19Cue *out) {
    return scoped_cue(0, out);
}

static int scoped_inputs(uint64_t owner, uint64_t id, const float *p) {
    if (!finiteInputs20(p)) return -1;
    auto &m = relink_efk::mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto *s = relink_efk::find(m, id);
    if (!s || s->owner != owner || (owner && !relink_efk::client(m, owner)) || s->stop || s->tail ||
        m.status != F8_READY)
        return -2;
    if (s->revision == UINT32_MAX) return -3;
    ++s->revision;
    std::copy_n(p, 4, s->inputs);
    return 0;
}
extern "C" int fxlab20_inputs(uint64_t id, const float *p) {
    return scoped_inputs(0, id, p);
}
static int scoped_trigger(uint64_t owner, uint64_t id, uint32_t index) {
    if (index >= 4) return -1;
    auto &m = relink_efk::mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto *s = relink_efk::find(m, id);
    if (!s || s->owner != owner || (owner && !relink_efk::client(m, owner)) || s->stop || s->tail ||
        m.status != F8_READY)
        return -2;
    if (s->pending[index] >= 4096) return -3;
    ++s->pending[index];
    return 0;
}
extern "C" int fxlab20_trigger(uint64_t id, uint32_t index) {
    return scoped_trigger(0, id, index);
}

extern "C" uint64_t fxlab25_play(uint64_t owner, uint32_t port, uint32_t seed, const F8Pose *pose,
                                 const float *inputs, const F25Tint *tint) {
    return scoped_play(owner, port, seed, pose, inputs, tint);
}
extern "C" int fxlab30_transform(uint64_t owner, uint64_t id, const F30Transform *value) {
    using namespace relink_efk;
    if (!value || value->bytes != sizeof(*value) || !validPose(value->pose) || value->pose.yaw != 0) return -1;
    const auto &a = value->axes;
    for (int i = 0; i < 3; ++i)
        for (int j = i; j < 3; ++j) {
            float dot = 0;
            for (int k = 0; k < 3; ++k)
                dot += a[i][k] * a[j][k];
            if (!std::isfinite(dot) || std::abs(dot - (i == j ? 1.f : 0.f)) > .001f) return -1;
        }
    float det = 0;
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        det += a[0][i] * (a[1][j] * a[2][k] - a[1][k] * a[2][j]);
    }
    if (!std::isfinite(det) || det < .998f) return -1;
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto *s = find(m, id);
    if (!s || s->owner != owner || (owner && !relink_efk::client(m, owner)) || s->stop || s->tail ||
        m.status != F8_READY)
        return -2;
    s->pose = value->pose;
    std::memcpy(s->axes, a, sizeof a);
    s->oriented = true;
    return 0;
}
#include "owners.inc"
#include "clients.inc"

#include "../mod_native_effects.h"
extern "C" const RmNativeEffectsV1 *rm_native_effects_v1(void) {
    static const RmNativeEffectsV1 table = {
        sizeof(RmNativeEffectsV1), RM_EFFECTS_ABI_V1,
        fxlab8_bank, fxlab8_status, fxlab8_tick, fxlab8_play, fxlab8_edit, fxlab8_poll, fxlab8_release,
        fxlab19_dependency, fxlab19_cue, fxlab20_play, fxlab20_inputs, fxlab20_trigger, fxlab21_get,
        fxlab22_get, fxlab25_play, fxlab30_transform, fxlab67_bank
    };
    return &table;
}

static const bool effectsPlaybackInstalled = [] {
    static const RmEffectsPlayback playback = {
        rm_native_effects_v1(), relink_efk::openClientTagged,
        [](const F8Frame *view) -> int { return view && relink_efk::validView(*view); },
        []() -> int {
            auto &m = relink_efk::mail();
            std::lock_guard<std::mutex> lock(m.mu);
            return m.busy;
        }};
    rm_effects_playback_install(&playback);
    return true;
}();
