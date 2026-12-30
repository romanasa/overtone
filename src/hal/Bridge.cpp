// On-demand unprivileged launchd job. Authentication is per message.
// The two peers get mappings of the same anonymous, RAM-backed SPSC buffer.
// No PCM goes through XPC. All changes to the leases run on the main queue.
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <new>
#include <cstdlib>
#include <cstring>
#include "../audio/Ring.h"

using namespace heq;
static Ring *ring;
static xpc_object_t shared;
static xpc_connection_t writer, reader;
// A mapping cannot be revoked from a suspended reader. Do not grant it
// to a second console account during the life of this launchd job.
static uid_t owner = 0;
static bool consoleUser(uid_t uid) {
    struct stat st{};
    return uid != 0 && stat("/dev/console", &st) == 0 && st.st_uid == uid;
}
// Only the authenticated playback peer can describe the route. Forward a
// bounded string, never a client-supplied XPC dictionary, UID or profile.
static void forwardRoute(const char *name) {
    if (!writer) return;
    auto update = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_string(update, "destination", name);
    xpc_connection_send_message(writer, update);
    xpc_release(update);
}
static void detach(xpc_connection_t peer) {
    if (writer == peer) {
        ring->driver.store(0);
        writer = nullptr;
    }
    if (reader == peer) {
        ring->player.store(0);
        ring->hardwareVolume.store(0);
        reader = nullptr;
        forwardRoute("");
    }
}

static void serve(xpc_connection_t peer, bool driver) {
    xpc_connection_set_target_queue(peer, dispatch_get_main_queue());
    const char *requirement = driver ? "anchor apple" : "cdhash H\"" PLAYER_HASH "\"";
    if (xpc_connection_set_peer_code_signing_requirement(peer, requirement)) {
        xpc_connection_cancel(peer);
        return;
    }
    xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
        if (xpc_get_type(msg) == XPC_TYPE_ERROR) {
            detach(peer);
            return;
        }
        if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY) return;
        if (auto name = xpc_dictionary_get_string(msg, "destination")) {
            if (!driver && peer == reader && xpc_connection_get_euid(peer) == owner &&
                consoleUser(owner) && xpc_dictionary_get_uint64(msg, "protocol") == protocol)
                forwardRoute(ring->player.load() && std::strlen(name) <= 2048 ? name : "");
            return;
        }
        auto reply = xpc_dictionary_create_reply(msg);
        if (!reply) return;
        auto uid = xpc_connection_get_euid(peer);
        auto &slot = driver ? writer : reader;
        // The writer must be an Apple-signed system service, never a user app.
        if (xpc_dictionary_get_uint64(msg, "protocol") != protocol ||
            !(driver ? uid < 500 : consoleUser(uid))) {
            xpc_dictionary_set_string(reply, "error", "нет доступа или не совпадает версия протокола");
        } else if (!driver && owner && owner != uid) {
            xpc_dictionary_set_string(reply, "error", "сменился пользователь, перезапустите Mac");
        } else if (slot && slot != peer) {
            xpc_dictionary_set_string(reply, "error", "другое подключение уже активно");
        } else {
            if (!driver) owner = uid;
            slot = peer;
            xpc_dictionary_set_value(reply, "memory", shared);
        }
        xpc_connection_send_message(peer, reply);
        xpc_release(reply);
    });
    xpc_connection_resume(peer);
}

static xpc_connection_t listenFor(const char *name, bool driver) {
    auto c = xpc_connection_create_mach_service(name, dispatch_get_main_queue(),
                                                XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!c) std::exit(3);
    xpc_connection_set_event_handler(c, ^(xpc_object_t event) {
        if (xpc_get_type(event) == XPC_TYPE_CONNECTION)
            serve((xpc_connection_t)event, driver);
    });
    xpc_connection_resume(c);
    return c;
}

int main() {
    const size_t page = size_t(getpagesize());
    const size_t bytes = (sizeof(Ring) + page - 1) / page * page;
    void *map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    if (map == MAP_FAILED) return 1;
    shared = xpc_shmem_create(map, bytes);
    if (!shared) return 2;
    ring = new (map) Ring{};
    listenFor(driverService, true);
    listenFor(playerService, false);
    // Stop delivering audio on a console-user change, even with a suspended client.
    auto watch = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    if (!watch) return 4;
    dispatch_source_set_timer(watch, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),
                              NSEC_PER_SEC, 100 * NSEC_PER_MSEC);
    dispatch_source_set_event_handler(watch, ^{
        if (reader && !consoleUser(xpc_connection_get_euid(reader))) {
            auto old = reader;
            detach(old);
            xpc_connection_cancel(old);
        }
    });
    dispatch_resume(watch);
    dispatch_main();
}
