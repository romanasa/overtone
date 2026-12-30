#pragma once
#include "../audio/Ring.h"
#include <dispatch/dispatch.h>
#include <sys/mman.h>
#include <xpc/xpc.h>
#include <os/log.h>

namespace heq::transport {
// Only these two atomics are touched by HAL callbacks. With sequential
// consistency, either a reader sees the new pointer or its reference is
// counted before the old mapping can be reclaimed on the control queue.
inline std::atomic<Ring *> tx{nullptr};
inline std::atomic<uint32_t> readers{0};
static_assert(std::atomic<Ring *>::is_always_lock_free);
template<class F> inline void withRing(F f) noexcept {
    ++readers;
    if (auto p = tx.load()) f(*p);
    --readers;
}

// A single queue owns all XPC and mapping state. The attempt number prevents
// stale replies, timeouts and cancellation events from affecting a new link.
inline dispatch_queue_t queue;
inline xpc_connection_t connection;
inline void (*routeChanged)(const char *);
inline uint64_t attempt = 0;
inline size_t mappedBytes = 0;
inline unsigned failures = 0;
inline void connect() noexcept;

inline void retry(Ring *old) noexcept {
    if (old && readers.load()) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_MSEC), queue, ^{ retry(old); });
        return;
    }
    if (old) munmap(old, mappedBytes);
    // Cover launchd registration and restart throttling, but stop retrying
    // when the service has been removed. Successful handshakes reset the budget.
    if (failures >= 7) {
        os_log_error(OS_LOG_DEFAULT, "HALEQ: bridge unavailable, restart Core Audio after installation");
        return;
    }
    const auto delay = (250 * NSEC_PER_MSEC) << failures++;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay), queue, ^{ connect(); });
}

inline void disconnect(uint64_t id) noexcept {
    if (id != attempt) return;
    ++attempt;
    auto old = tx.exchange(nullptr);
    if (old) {
        old->driver.store(0);
        routeChanged("");
    }
    if (connection) {
        xpc_connection_cancel(connection);
        xpc_release(connection);
        connection = nullptr;
    }
    retry(old);
}

inline void connect() noexcept {
    const uint64_t id = ++attempt;
    connection = xpc_connection_create_mach_service(driverService, queue,
                                                    XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!connection) return disconnect(id);
    const int error = xpc_connection_set_peer_code_signing_requirement(connection,
                                          "cdhash H\"" BRIDGE_HASH "\"");
    xpc_connection_set_event_handler(connection, ^(xpc_object_t event) {
        if (xpc_get_type(event) == XPC_TYPE_ERROR) disconnect(id);
        else if (id == attempt && tx.load() && xpc_get_type(event) == XPC_TYPE_DICTIONARY) {
            if (auto name = xpc_dictionary_get_string(event, "destination")) routeChanged(name);
        }
    });
    xpc_connection_resume(connection);
    if (error) return disconnect(id); // never send without the signing check
    auto hello = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_uint64(hello, "protocol", protocol);
    xpc_connection_send_message_with_reply(connection, hello, queue, ^(xpc_object_t reply) {
        if (id != attempt) return;
        auto obj = xpc_get_type(reply) == XPC_TYPE_DICTIONARY ?
                   xpc_dictionary_get_value(reply, "memory") : nullptr;
        void *map = nullptr;
        const auto bytes = obj && xpc_get_type(obj) == XPC_TYPE_SHMEM ? xpc_shmem_map(obj, &map) : 0;
        auto p = static_cast<Ring *>(map);
        if (!p || bytes < sizeof(Ring) || p->version != protocol) {
            if (map && bytes) munmap(map, bytes);
            return disconnect(id);
        }
        mappedBytes = bytes;
        failures = 0;
        tx.store(p);
        p->driver.store(1);
    });
    xpc_release(hello);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), queue, ^{
        if (id == attempt && !tx.load()) disconnect(id);
    });
}
} // namespace heq::transport

inline void TransportInit(void (*routeChanged)(const char *)) noexcept {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        heq::transport::routeChanged = routeChanged;
        heq::transport::queue = dispatch_queue_create("local.haleq.connection", DISPATCH_QUEUE_SERIAL);
        dispatch_async(heq::transport::queue, ^{ heq::transport::connect(); });
    });
}
inline void TransportReset() noexcept {
    heq::transport::withRing([](heq::Ring &q) { q.restart(); });
}
inline bool TransportHardwareVolume() noexcept {
    bool linked = false;
    heq::transport::withRing([&](heq::Ring &q) {
        linked = q.hardwareVolume.load(std::memory_order_relaxed) != 0;
    });
    return linked;
}
inline void TransportWrite(const float *stereo, uint32_t frames) noexcept {
    heq::transport::withRing([=](heq::Ring &q) { q.write(stereo, frames); });
}
