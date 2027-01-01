// Scope ownership lives entirely on the host. Tables contain no plugin callbacks.
namespace relink_efk {
static uint64_t openClientTagged(void *tag) {
    auto &m = mail();
    std::lock_guard<std::mutex> l(m.mu);
    if (m.status != F8_READY || !m.nextOwner) return 0;
    for (auto &c : m.clients)
        if (!c.token) {
            c = Client{};
            c.token = m.nextOwner++;
            c.tag = tag;
            c.routes.fill(F8_MAX_EFFECTS);
            std::fprintf(stderr, "[FX21] open owner=%llu\n", (unsigned long long)c.token);
            return c.token;
        }
    return 0;
}
static uint64_t openClient() {
    return openClientTagged(ownerTagGetterFn ? ownerTagGetterFn() : nullptr);
}
static int closeClient(uint64_t token) {
    auto &m = mail();
    std::lock_guard<std::mutex> l(m.mu);
    auto *c = client(m, token);
    if (!c) return -2;
    unsigned cancelled = 0;
    for (auto &s : m.slots)
        if (s.id && s.owner == token) {
            s.stop = true;
            ++cancelled;
        }
    std::fprintf(stderr, "[FX21] close owner=%llu pending=%u posted=%u unread=%u lost=%u\n",
                 (unsigned long long)token, cancelled, c->posted, c->pending, c->lost);
    *c = Client{};
    return 0;
}
static int bindClient(uint64_t token, uint32_t port, uint32_t key) {
    auto &m = mail();
    std::lock_guard<std::mutex> l(m.mu);
    auto *c = client(m, token);
    if (!c || m.status != F8_READY) return -2;
    if (port >= F8_MAX_EFFECTS || key >= m.pack.groups || m.blocked[key]) return -1;
    if (c->ticket && !c->answer && c->port == port) return -3;
    c->routes[port] = key;
    return 0;
}
} // namespace relink_efk
extern "C" int fxlab21_get(F21Api *out) {
    if (!out || out->abi != 1 || out->bytes < sizeof(*out)) return -1;
    *out = {
        sizeof(F21Api),
        1,
        relink_efk::openClient,
        relink_efk::closeClient,
        relink_efk::bindClient,
        [](uint64_t owner, uint32_t key, uint32_t seed, const F8Pose *pose, const float *p) -> uint64_t {
            return owner ? scoped_play(owner, key, seed, pose, p) : 0;
        },
        [](uint64_t owner, uint64_t id, uint32_t op, const F8Pose *pose) {
            return owner ? scoped_edit(owner, id, op, pose) : -2;
        },
        [](uint64_t owner, uint64_t id, F8Query *q) { return owner ? scoped_poll(owner, id, q) : -2; },
        [](uint64_t owner, uint64_t id, const float *p) { return owner ? scoped_inputs(owner, id, p) : -2; },
        [](uint64_t owner, uint64_t id, uint32_t idx) { return owner ? scoped_trigger(owner, id, idx) : -2; },
        [](uint64_t owner, F19Cue *out) { return owner ? scoped_cue(owner, out) : -2; }};
    return 0;
}
namespace relink_efk {
static int submit22(uint64_t owner, uint32_t port, const F8Asset *a, uint32_t count, uint64_t *ticket) {
    if (!ticket || !owner || port >= F8_MAX_EFFECTS || !a || !count || count > F8_MAX_ASSETS) return -1;
    *ticket = 0;
    try {
        Incoming in;
        in.owner = owner;
        in.port = port;
        int err = validateFiles(a, count, in.pack, in.bytes);
        if (err) return err;
        if (in.pack.groups != 1) return -8;
        for (auto &f : in.pack.files)
            if (f.first.size() > 170) return -9;
        auto &m = mail();
        std::lock_guard<std::mutex> lock(m.mu);
        auto *c = client(m, owner);
        if (!c || m.status != F8_READY) return -10;
        if (m.busy || !m.sequence) return -11;
        if (m.bankFiles + count > F8_MAX_ASSETS || m.bankBytes + in.bytes > 16u * 1024 * 1024) return -12;
        in.ticket = m.sequence++;
        *ticket = in.ticket;
        m.job = std::move(in);
        m.busy = true;
        c->ticket = *ticket;
        c->port = port;
        c->answer = 0;
        c->destination = F8_MAX_EFFECTS;
        return 0;
    } catch (...) {
        return -6;
    }
}
static int result22(uint64_t owner, uint64_t ticket, uint32_t *dest) {
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto *c = client(m, owner);
    if (!c || !ticket || c->ticket != ticket || !dest) return -1;
    *dest = c->destination;
    return c->answer;
}
static int unbind22(uint64_t owner, uint32_t port) {
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    auto *c = client(m, owner);
    if (!c || port >= F8_MAX_EFFECTS) return -1;
    if (c->ticket && !c->answer && c->port == port) return -3;
    c->routes[port] = F8_MAX_EFFECTS;
    return 0;
}
static int resident22(uint64_t owner) {
    auto &m = mail();
    std::lock_guard<std::mutex> lock(m.mu);
    if (!client(m, owner)) return -1;
    int n = 0;
    for (const auto &x : m.external)
        if (x.owner == owner) ++n;
    return n;
}
} // namespace relink_efk
extern "C" int fxlab22_get(F22Api *out) {
    if (!out || out->bytes < sizeof(*out) || out->abi != 1) return -1;
    *out = {sizeof(F22Api),        1, relink_efk::submit22, relink_efk::result22, relink_efk::unbind22,
            relink_efk::resident22};
    return 0;
}
