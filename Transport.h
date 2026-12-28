#pragma once
#include "Ring.h"
#include <dispatch/dispatch.h>
#include <sys/mman.h>
#include <xpc/xpc.h>
#include <os/log.h>

// One mapping for the lifetime of the loaded driver. Never unmap behind WriteMix.
// No IPC or allocation from the HAL render thread.
namespace heq {
inline std::atomic<Ring *> tx{nullptr};
inline xpc_connection_t driverLink;
inline bool interrupted = false; // only accessed on the serial XPC queue
static_assert(std::atomic<Ring *>::is_always_lock_free);
}
inline void TransportInit() noexcept {
    using namespace heq;
    if (driverLink) return;
    auto queue = dispatch_queue_create("local.haleq.connection", DISPATCH_QUEUE_SERIAL);
    driverLink = xpc_connection_create_mach_service(driverService, queue,
                                             XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!driverLink || xpc_connection_set_peer_code_signing_requirement(driverLink,
                                          "cdhash H\"" BRIDGE_HASH "\"")) {
        os_log_error(OS_LOG_DEFAULT, "HALEQ: cannot open bridge");
        return;
    }
    xpc_connection_set_event_handler(driverLink, ^(xpc_object_t event) {
        if (xpc_get_type(event) == XPC_TYPE_ERROR) {
            interrupted = true;
            tx.store(nullptr);
            os_log_error(OS_LOG_DEFAULT, "HALEQ: bridge disconnected");
        }
    });
    xpc_connection_resume(driverLink);
    auto hello = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_uint64(hello, "protocol", protocol);
    xpc_connection_send_message_with_reply(driverLink, hello, queue, ^(xpc_object_t reply) {
        if (interrupted) return;
        auto obj = xpc_get_type(reply) == XPC_TYPE_DICTIONARY ?
                   xpc_dictionary_get_value(reply, "memory") : nullptr;
        void *map = nullptr;
        if (obj && xpc_get_type(obj) == XPC_TYPE_SHMEM &&
            xpc_shmem_map(obj, &map) >= sizeof(Ring) && map) {
            auto p = static_cast<Ring *>(map);
            if (p->version == protocol) {
                tx.store(p, std::memory_order_release);
                p->driver.store(1);
                return;
            }
        }
        os_log_error(OS_LOG_DEFAULT, "HALEQ: no shared ring from bridge");
    });
    xpc_release(hello);
    dispatch_release(queue);
}
inline void TransportReset() noexcept {
    if (auto q = heq::tx.load(std::memory_order_acquire)) q->restart();
}
inline void TransportWrite(const float *stereo, uint32_t frames) noexcept {
    if (auto q = heq::tx.load(std::memory_order_acquire)) q->write(stereo, frames);
}
