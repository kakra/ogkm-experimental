// SPDX-License-Identifier: MIT
#include "pipewiresource.h"

#include "audiochannel.h"
#include "pwprofiler.h"

// impl.h for pw_context_load_module(); profiler.h needs what it brings.
#include <pipewire/impl.h>
#include <pipewire/extensions/profiler.h>
#include <spa/utils/string.h>

#include <cerrno>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

namespace {

// A node, bound for its full properties: the registry's leave out the
// process id.
struct NodeProxy
{
    PipeWireSource::Impl *d = nullptr;
    uint32_t id = 0;
    pw_proxy *proxy = nullptr;
    spa_hook proxyListener{};
    spa_hook objectListener{};
    AudioChannel::NodeInfo info;
};

std::string lookup(const spa_dict *props, const char *key)
{
    const char *value = props ? spa_dict_lookup(props, key) : nullptr;
    return value ? value : "";
}

// The properties a node has, over what was known of it.
void readProps(const spa_dict *props, AudioChannel::NodeInfo &info)
{
    if (!props)
        return;
    auto take = [&](std::string &field, const char *key) {
        std::string value = lookup(props, key);
        if (!value.empty())
            field = std::move(value);
    };
    take(info.name, PW_KEY_NODE_NAME);
    take(info.description, PW_KEY_NODE_DESCRIPTION);
    if (info.description.empty())
        take(info.description, PW_KEY_NODE_NICK);
    take(info.app, PW_KEY_APP_NAME);
    take(info.binary, PW_KEY_APP_PROCESS_BINARY);
    take(info.media, PW_KEY_MEDIA_NAME);
    take(info.mediaClass, PW_KEY_MEDIA_CLASS);
    const std::string pid = lookup(props, PW_KEY_APP_PROCESS_ID);
    if (!pid.empty())
        info.pid = std::atoi(pid.c_str());
}

} // namespace

struct PipeWireSource::Impl
{
    explicit Impl(AudioChannel &channel) : channel(channel) {}

    AudioChannel &channel;
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    spa_hook coreListener{};
    pw_registry *registry = nullptr;
    spa_hook registryListener{};
    pw_proxy *profiler = nullptr;
    spa_hook profilerListener{};
    int syncSeq = -1;
    std::map<uint32_t, std::unique_ptr<NodeProxy>> nodes;

    void addNode(uint32_t id, const spa_dict *props);
};

namespace {

void onNodeInfo(void *data, const pw_node_info *info)
{
    auto *n = static_cast<NodeProxy *>(data);
    if (!(info->change_mask & PW_NODE_CHANGE_MASK_PROPS))
        return;
    readProps(info->props, n->info);
    n->d->channel.setNode(n->id, n->info);
}

void onNodeDestroy(void *data)
{
    auto *n = static_cast<NodeProxy *>(data);
    spa_hook_remove(&n->proxyListener);
    spa_hook_remove(&n->objectListener);
    n->proxy = nullptr;
}

pw_node_events makeNodeEvents()
{
    pw_node_events e{};
    e.version = PW_VERSION_NODE_EVENTS;
    e.info = onNodeInfo;
    return e;
}
const pw_node_events kNodeEvents = makeNodeEvents();

pw_proxy_events makeProxyEvents()
{
    pw_proxy_events e{};
    e.version = PW_VERSION_PROXY_EVENTS;
    e.destroy = onNodeDestroy;
    return e;
}
const pw_proxy_events kProxyEvents = makeProxyEvents();

void onProfile(void *data, const spa_pod *pod)
{
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    d->channel.post(parseProfile(pod));
}

pw_profiler_events makeProfilerEvents()
{
    pw_profiler_events e{};
    e.version = PW_VERSION_PROFILER_EVENTS;
    e.profile = onProfile;
    return e;
}
const pw_profiler_events kProfilerEvents = makeProfilerEvents();

void onGlobal(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props)
{
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    if (spa_streq(type, PW_TYPE_INTERFACE_Node)) {
        d->addNode(id, props);
    } else if (spa_streq(type, PW_TYPE_INTERFACE_Profiler) && !d->profiler) {
        d->profiler = static_cast<pw_proxy *>(pw_registry_bind(d->registry, id, type, PW_VERSION_PROFILER, 0));
        if (d->profiler)
            pw_proxy_add_object_listener(d->profiler, &d->profilerListener, &kProfilerEvents, d);
    }
}

void onGlobalRemove(void *data, uint32_t id)
{
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    auto it = d->nodes.find(id);
    if (it == d->nodes.end())
        return;
    if (it->second->proxy)
        pw_proxy_destroy(it->second->proxy);
    d->nodes.erase(it);
    d->channel.removeNode(id);
}

pw_registry_events makeRegistryEvents()
{
    pw_registry_events e{};
    e.version = PW_VERSION_REGISTRY_EVENTS;
    e.global = onGlobal;
    e.global_remove = onGlobalRemove;
    return e;
}
const pw_registry_events kRegistryEvents = makeRegistryEvents();

void onCoreDone(void *data, uint32_t id, int seq)
{
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    // The registry's first round is through: is there a profiler?
    if (id != PW_ID_CORE || seq != d->syncSeq)
        return;
    if (d->profiler)
        d->channel.setSource(true);
    else
        d->channel.setSource(false, "PipeWire offers no profiler (module-profiler is not loaded)");
}

void onCoreError(void *data, uint32_t id, int, int res, const char *message)
{
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    if (id == PW_ID_CORE && res == -EPIPE)
        d->channel.setSource(false, std::string("Lost the connection to PipeWire: ") + (message ? message : ""));
}

pw_core_events makeCoreEvents()
{
    pw_core_events e{};
    e.version = PW_VERSION_CORE_EVENTS;
    e.done = onCoreDone;
    e.error = onCoreError;
    return e;
}
const pw_core_events kCoreEvents = makeCoreEvents();

} // namespace

void PipeWireSource::Impl::addNode(uint32_t id, const spa_dict *props)
{
    auto n = std::make_unique<NodeProxy>();
    n->d = this;
    n->id = id;
    readProps(props, n->info);
    channel.setNode(id, n->info);
    n->proxy = static_cast<pw_proxy *>(pw_registry_bind(registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
    if (n->proxy) {
        pw_proxy_add_listener(n->proxy, &n->proxyListener, &kProxyEvents, n.get());
        pw_proxy_add_object_listener(n->proxy, &n->objectListener, &kNodeEvents, n.get());
    }
    nodes[id] = std::move(n);
}

PipeWireSource::PipeWireSource(AudioChannel &channel) : d(std::make_unique<Impl>(channel)) {}

PipeWireSource::~PipeWireSource()
{
    if (d->loop)
        pw_thread_loop_stop(d->loop);
    if (d->core)
        pw_core_disconnect(d->core);    // destroys the proxies
    d->nodes.clear();
    if (d->context)
        pw_context_destroy(d->context);
    if (d->loop)
        pw_thread_loop_destroy(d->loop);
}

bool PipeWireSource::start()
{
    pw_init(nullptr, nullptr);
    d->loop = pw_thread_loop_new("gpuwatch-pipewire", nullptr);
    if (!d->loop) {
        d->channel.setSource(false, "Cannot create PipeWire's loop");
        return false;
    }
    d->context = pw_context_new(pw_thread_loop_get_loop(d->loop), nullptr, 0);
    if (!d->context) {
        d->channel.setSource(false, "Cannot create a PipeWire context");
        return false;
    }
    // The module brings the Profiler interface's marshalling to this
    // client too; without it the server's profiler cannot be bound.
    pw_context_load_module(d->context, PW_EXTENSION_MODULE_PROFILER, nullptr, nullptr);
    d->core = pw_context_connect(d->context, nullptr, 0);
    if (!d->core) {
        d->channel.setSource(false, "PipeWire is not running");
        return false;
    }
    pw_core_add_listener(d->core, &d->coreListener, &kCoreEvents, d.get());
    d->registry = pw_core_get_registry(d->core, PW_VERSION_REGISTRY, 0);
    pw_registry_add_listener(d->registry, &d->registryListener, &kRegistryEvents, d.get());
    d->syncSeq = pw_core_sync(d->core, PW_ID_CORE, 0);
    if (pw_thread_loop_start(d->loop) < 0) {
        d->channel.setSource(false, "Cannot start PipeWire's thread");
        return false;
    }
    return true;
}
