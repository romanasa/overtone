// Native foreground test player. No input unit, device tap, or recording API.
#include <AudioUnit/AudioUnit.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include "Devices.h"
#include "VolumeControls.h"
#include "Ring.h"
#include "TestSignal.h"
#include "LiveProtocol.h"

namespace {
using namespace heq;
using namespace heq::audio;
volatile sig_atomic_t stopping = 0;
void signalStop(int) { stopping = 1; }
std::atomic<bool> disconnected{false}, silentProbe{false};
std::atomic<Ring *> mapping{nullptr};
std::atomic<uint32_t> callbacks{0}, invalidBuffers{0};
Renderer renderer;
TestSignal test;
BluetoothWakeGate wakeGate;

// Both Mach clocks use the same ticks. Only continuous time includes sleep.
// Read it first so preemption can only reduce the difference on the callback.
uint64_t sleepTime() noexcept {
    const auto continuous = mach_continuous_time();
    return BluetoothWakeGate::slept(continuous, mach_absolute_time());
}

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Protocol messages fit in one atomic pipe write. A slow UI may lose meter
// samples, but it must never block cleanup or stall route monitoring.
bool emit(const char *line, bool meter = false) {
    const size_t n = std::strlen(line);
    ssize_t bytes;
    do { bytes = write(STDOUT_FILENO, line, n); } while (bytes < 0 && errno == EINTR);
    if (meter && bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
    return bytes == ssize_t(n);
}

struct Live : LiveCommands {
    bool failed = false, switched = false, eof = false;

    bool pump(int timeoutMs) {
        if (quit || stopping || failed) return false;
        pollfd p{STDIN_FILENO, POLLIN, 0};
        auto status = poll(&p, 1, timeoutMs);
        if (status < 0 && errno == EINTR) return !stopping;
        if (status == 0) return true;
        if (status < 0 || (p.revents & (POLLERR | POLLNVAL))) {
            failed = true;
            return false;
        }
        // Bound each iteration to keep the watchdog responsive under rapid edits.
        char buffer[8192];
        for (int i = 0; i < 4 && !quit && !stopping; ++i) {
            const ssize_t size = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
            if (size == 0) {
                eof = true;
                quit = true;
                break;
            }
            if (size < 0 || !feed(buffer, size_t(size))) {
                failed = true;
                return false;
            }
        }
        return !quit && !stopping;
    }

    bool begin() {
        for (int fd : {STDIN_FILENO, STDOUT_FILENO}) {
            if (fd == STDOUT_FILENO && isatty(fd)) continue;
            const int flags = fcntl(fd, F_GETFL);
            if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK)) {
                failed = true;
                return false;
            }
        }
        auto limit = Clock::now() + 5s;
        while (!received && Clock::now() < limit)
            if (!pump(50)) return false;
        failed = !received;
        return received;
    }

    void publish() {
        if (pending && renderer.configure(config)) {
            renderer.enabled.store(enabled);
            pending = false;
        }
    }
};

bool canceled(Live *live) {
    return stopping || (live && !live->pump(0));
}

bool selectOutput(AudioDeviceID id, const std::string& target,
                  AudioDeviceID from, const std::string& source) {
    if (!id || !from || uid(id) != target || current() != from || uid(from) != source) return false;
    auto addr = prop(outputKey);
    if (AudioObjectSetPropertyData(systemID, &addr, 0, nullptr, sizeof(id), &id)) return false;
    for (int n = 0; n < 40; ++n) {
        const auto selected = current();
        if (selected == id) return uid(id) == target;
        if (selected && selected != from) return false;
        usleep(50000);
    }
    return false;
}
// "list" is safe to use during playback. Distinguish an unsupported flag
// from a device that explicitly opts out of a default-output role.
char deviceFlag(AudioDeviceID id, UInt32 selector, UInt32 scope) {
    const auto address = prop(selector, scope);
    UInt32 value = 0, size = sizeof(value);
    if (AudioObjectGetPropertyData(id, &address, 0, nullptr, &size, &value) || size != sizeof(value))
        return '?';
    return value ? '1' : '0';
}
void showDevices() {
    const auto selected = current();
    const auto alerts = get<AudioDeviceID>(systemID, kAudioHardwarePropertyDefaultSystemOutputDevice);
    const auto output = kAudioObjectPropertyScopeOutput;
    puts("* основной выход   [оповещения] выход системных звуков");
    for (auto d : devices()) {
        int out = channels(d, output);
        const bool overtone = uid(d) == testUID;
        if (out <= 0 && !overtone) continue;
        const auto rate = rateFor(d);
        const char *label = overtone ? "  [Overtone]" : "";
        if (isBluetooth(d))
            label = stereoFormat(out, rate) ? "  [Bluetooth]" : "  [Bluetooth · требуется стерео]";
        printf(" %s %s   %.0f Hz  OUT %d  IN %d%s%s  hidden=%c defaultable=%c alerts-capable=%c%s%s\n",
               d == selected ? "*" : " ", name(d).c_str(), rate, out,
               channels(d, kAudioObjectPropertyScopeInput), label, d == alerts ? "  [оповещения]" : "",
               deviceFlag(d, kAudioDevicePropertyIsHidden, kAudioObjectPropertyScopeGlobal),
               deviceFlag(d, kAudioDevicePropertyDeviceCanBeDefaultDevice, output),
               deviceFlag(d, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, output),
               overtone ? " terminal=" : "", overtone ? overtoneTerminal(d) : "");
    }
}

// Lock and crash journal contain only the original output UID. The wrapper can
// recover after an abnormal exit without overwriting a manual device change.
int journal = -1;
bool lockJournal() {
    const char *home = getenv("HOME");
    if (!home || home[0] != '/') return false;
    const std::string path = std::string(home) + "/.local.haleq.route";
    journal = open(path.c_str(), O_NOFOLLOW | O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    struct stat st{};
    if (journal < 0 || fstat(journal, &st) || !S_ISREG(st.st_mode) ||
        st.st_uid != getuid() || st.st_nlink != 1 || flock(journal, LOCK_EX | LOCK_NB)) {
        fprintf(stderr, "Закройте другой экземпляр Overtone или проверьте права на ~/.local.haleq.route.\n");
        return false;
    }
    return true;
}
bool saveRoute(const std::string &u) {
    return validSavedRoute(u) &&
        ftruncate(journal, 0) == 0 &&
        pwrite(journal, u.data(), u.size(), 0) == ssize_t(u.size()) && fsync(journal) == 0;
}
struct SystemRoutes {
    AudioDeviceID currentID() const { return current(); }
    std::string identity(AudioDeviceID id) const { return uid(id); }
    AudioDeviceID lookup(const std::string& saved) const { return find(saved); }
    bool playable(AudioDeviceID id) const { return audio::playable(id, rateFor(id)); }
    bool levels(AudioDeviceID id, AudioDeviceID eq, const std::string& saved,
                Level& device, Level& slider) const {
        VolumeControls controls;
        return controls.prepare(id, eq, saved) && controls.readPhysical(device) &&
               controls.readVirtual(slider);
    }
    bool select(AudioDeviceID id, const std::string& target,
                AudioDeviceID from, const std::string& source) const {
        return selectOutput(id, target, from, source);
    }
};

bool recover(bool quiet, SessionRoute session = {}, const char *expected = nullptr) {
    char buf[routeLimit];
    const auto n = pread(journal, buf, sizeof(buf), 0);
    if (n < 0) return false;
    const std::string saved(buf, size_t(n));
    if (expected && saved != expected) return false;
    for (int i = 0; i < 20 && uid(current()).empty(); ++i) usleep(50000);
    SystemRoutes routes;
    const auto result = restoreRoute(routes, saved, session);
    if (result == Recovery::failed) {
        fprintf(stderr, "Поставьте музыку на паузу. Проверьте громкость и выберите выход в Системных настройках → Звук.\n");
        return false;
    }
    if (!quiet && result == Recovery::restored) puts("Восстановлен исходный выход.");
    return !n || ftruncate(journal, 0) == 0;
}

Ring *connectBridge(Live *live, xpc_connection_t& bridge) {
    auto c = xpc_connection_create_mach_service(playerService, nullptr,
                                              XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!c) return nullptr;
    xpc_connection_set_event_handler(c, ^(xpc_object_t e) {
        if (xpc_get_type(e) == XPC_TYPE_ERROR) disconnected.store(true);
    });
    xpc_connection_resume(c);
    auto hello = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_uint64(hello, "protocol", protocol);
    auto ready = dispatch_semaphore_create(0);
    xpc_connection_send_message_with_reply(c, hello, dispatch_get_global_queue(0, 0),
        ^(xpc_object_t reply) {
            if (xpc_get_type(reply) == XPC_TYPE_DICTIONARY) {
                auto obj = xpc_dictionary_get_value(reply, "memory");
                void *ptr = nullptr;
                if (obj && xpc_get_type(obj) == XPC_TYPE_SHMEM &&
                    xpc_shmem_map(obj, &ptr) >= sizeof(Ring) && ptr &&
                    static_cast<Ring *>(ptr)->version == protocol) {
                    mapping.store(static_cast<Ring *>(ptr));
                } else if (auto err = xpc_dictionary_get_string(reply, "error"))
                    fprintf(stderr, "Bridge: %s\n", err);
            } else fprintf(stderr, "Bridge: нет доступа или служба не запущена.\n");
            dispatch_semaphore_signal(ready);
        });
    xpc_release(hello);
    // On cancellation the pending reply can still signal this semaphore.
    // Keep it alive until process exit in that case.
    const auto deadline = Clock::now() + 5s;
    while (Clock::now() < deadline && !canceled(live) && !disconnected.load()) {
        if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 50*NSEC_PER_MSEC)) == 0) {
            dispatch_release(ready);
            bridge = c;
            return mapping.load();
        }
    }
    return nullptr;
}

// Metadata follows the same authenticated connection as the playback lease.
// Never ask the HAL plug-in to enumerate or open another audio device.
void publishRoute(xpc_connection_t bridge, const std::string& destination) {
    auto msg = xpc_dictionary_create(nullptr, nullptr, 0);
    xpc_dictionary_set_uint64(msg, "protocol", protocol);
    xpc_dictionary_set_string(msg, "destination", destination.c_str());
    xpc_connection_send_message(bridge, msg);
    xpc_release(msg);
}

OSStatus callback(void *context, AudioUnitRenderActionFlags *, const AudioTimeStamp *,
                  UInt32, UInt32 n, AudioBufferList *data) {
    if (!data || data->mNumberBuffers != 1 || !data->mBuffers[0].mData ||
        data->mBuffers[0].mNumberChannels != 2 || n > 8192 ||
        data->mBuffers[0].mDataByteSize < n * sizeof(Frame)) {
        invalidBuffers.fetch_add(1);
        return kAudio_ParamError;
    }
    float *samples = static_cast<float *>(data->mBuffers[0].mData);
    if (wakeGate.needsProbe(sleepTime)) {
        std::memset(samples, 0, n * sizeof(Frame));
        return noErr; // Block both music and a pending test tone until the watchdog runs.
    }
    if (context) {
        static_cast<TestSignal *>(context)->render(samples, n);
    } else {
        if (silentProbe.load(std::memory_order_acquire)) std::memset(samples, 0, n * sizeof(Frame));
        else renderer.render(samples, n);
        if (n) callbacks.fetch_add(1, std::memory_order_relaxed);
    }
    // The callback itself may have been suspended mid-render.
    if (wakeGate.needsProbe(sleepTime)) std::memset(samples, 0, n * sizeof(Frame));
    return noErr;
}

bool check(OSStatus s, const char *op) {
    if (s) fprintf(stderr, "%s: OSStatus %d\n", op, int(s));
    return s == noErr;
}
struct Output {
    AudioUnit unit = nullptr;
    ~Output() { stop(); }
    void stop() {
        if (!unit) return;
        AudioOutputUnitStop(unit);
        AudioUnitUninitialize(unit);
        AudioComponentInstanceDispose(unit);
        unit = nullptr;
    }
    bool boundTo(AudioDeviceID dest) const {
        AudioDeviceID actual = 0;
        UInt32 size = sizeof(actual);
        return unit && AudioUnitGetProperty(unit, kAudioOutputUnitProperty_CurrentDevice,
                      kAudioUnitScope_Global, 0, &actual, &size) == noErr && actual == dest;
    }
    bool start(AudioDeviceID d, TestSignal *signal = nullptr) {
        AudioComponentDescription desc{kAudioUnitType_Output, kAudioUnitSubType_HALOutput,
                                       kAudioUnitManufacturer_Apple, 0, 0};
        auto component = AudioComponentFindNext(nullptr, &desc);
        if (!component || !check(AudioComponentInstanceNew(component, &unit), "AUHAL")) return false;
        auto set = [&](UInt32 key, UInt32 scope, UInt32 bus, const auto &v, const char *op) {
            return check(AudioUnitSetProperty(unit, key, scope, bus, &v, sizeof(v)), op);
        };
        // Bus 1 is the physical input. Bus 0's input *scope* is the PCM
        // supplied by our render callback for playback, not a microphone.
        if (!set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, UInt32(0), "Отключение входа") ||
            !set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, UInt32(1), "Включение выхода") ||
            !set(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, d, "Выбор выхода")) return false;
        UInt32 input = 1, size = sizeof(input);
        if (!check(AudioUnitGetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input,
                                        1, &input, &size), "Проверка входа") || input != 0) return false;
        AudioStreamBasicDescription fmt{signal ? 48000.0 : renderer.rate, kAudioFormatLinearPCM,
            kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0};
        AURenderCallbackStruct cb{callback, signal};
        return set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, fmt, "Настройка стереоформата") &&
               set(kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, cb, "Настройка обработки звука") &&
               check(AudioUnitInitialize(unit), "Подготовка выхода") &&
               check(AudioOutputUnitStart(unit), "Запуск выхода");
    }
};

// Some devices do not expose this flag. In that case rely on callback
// progress, but never treat an explicit "stopped" as a working endpoint.
bool allowsPlayback(AudioDeviceID device) {
    auto address = prop(kAudioDevicePropertyDeviceIsRunning);
    UInt32 running = 0, size = sizeof(running);
    return AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &running) != noErr ||
           size != sizeof(running) || running != 0;
}

// One non-blocking step per watchdog interval. Keep the virtual output selected
// and process live commands normally, even during a long headset call.
struct BluetoothWait {
    using State = BluetoothReconnect::State;
    using Probe = BluetoothReconnect::Probe;
    BluetoothReconnect policy;
    State notice = State::ready;

    bool active() const { return notice != State::ready; }

    bool poll(Output& out, Output& generator, const std::string& original,
              AudioDeviceID eq, AudioDeviceID& dest, bool defaultKnown, VolumeControls *relink) {
        if (!active()) {
            silentProbe.store(true, std::memory_order_release);
            generator.stop();
            out.stop();
        }
        auto& ring = *renderer.ring;
        ring.read.store(ring.written.load()); // Discard anything played while disconnected.
        auto id = defaultKnown ? find(original) : 0;
        const double rate = rateFor(id);
        const auto state = policy.observe(Clock::now(), original, id, uid(id), isBluetooth(id),
            get<UInt32>(id, kAudioDevicePropertyDeviceIsAlive),
            id ? channels(id, kAudioObjectPropertyScopeOutput) : 0, rate);
        if (state != State::ready && state != notice) {
            notice = state;
            if (!emit(state == State::stereo ? "WAIT STEREO\n" : "WAIT DEVICE\n")) return false;
        }
        if (state != State::ready) {
            if (out.unit) {
                out.stop();
                policy.failed(Clock::now());
            }
            return true;
        }

        // Both the warm-up and the playback unit start silent. Recheck the
        // UID, stereo format and binding on each tick, including after close.
        if (!out.unit) {
            dest = id;
            renderer.rate = rate;
            callbacks.store(0);
            invalidBuffers.store(0);
            if (out.start(dest)) {
                policy.started(Clock::now());
                return true;
            }
        } else if (dest == id && renderer.rate == rate && out.boundTo(dest) && !invalidBuffers.load()) {
            const auto result = policy.probe(Clock::now(), callbacks.load(), allowsPlayback(dest), [&] {
                return !relink || (relink->prepare(dest, eq, original) && VolumeLink::controlsReady(*relink));
            });
            if (result == Probe::wait) return true;
            if (result == Probe::reopen) {
                out.stop();
                return true; // The next tick opens a fresh instance for music.
            }
            if (result == Probe::play) {
                if (current() != eq || uid(eq) != testUID || stopping || disconnected.load() || !ring.driver.load() ||
                    !ring.player.load()) return true; // Watchdog handles exit or manual switch.
                renderer.reopen(rate);
                notice = State::ready;
                policy = {};
                // Player first rebinds volume to the verified device.
                return true;
            }
        }
        out.stop();
        policy.failed(Clock::now());
        return true;
    }
};

struct Terminal {
    termios previous{};
    bool changed = false;
    bool start() {
        if (tcgetattr(STDIN_FILENO, &previous)) return false;
        termios t = previous;
        t.c_lflag &= ~(ICANON | ECHO);
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        changed = tcsetattr(STDIN_FILENO, TCSANOW, &t) == 0;
        return changed;
    }
    ~Terminal() { if (changed) tcsetattr(STDIN_FILENO, TCSANOW, &previous); }
};

int run(bool probeOnly, SessionRoute& session, Live *live = nullptr) {
    AudioDeviceID dest = current(), eq = find(testUID);
    std::string old = uid(dest);
    // Do not apply a device-specific profile if the user unplugged the
    // headphones between the GUI choosing a profile and this process starting.
    const char *expected = std::getenv("HALEQ_EXPECTED_UID");
    if (live && expected && old != expected) return 10;
    if (!eq || channels(eq, kAudioObjectPropertyScopeInput) != 0 ||
        channels(eq, kAudioObjectPropertyScopeOutput) != 2 || rateFor(eq) != 48000) {
        fprintf(stderr, "Нужен Overtone без входов, со стереовыходом 48 кГц. Проверьте установку и перезапуск Core Audio.\n");
        return 2;
    }
    const bool bluetooth = isBluetooth(dest);
    const double rate = rateFor(dest);
    if (!dest || old.empty() || dest == eq || !playable(dest, rate)) {
        if (bluetooth)
            fprintf(stderr, "Для Bluetooth нужен стереовыход 44,1–96 кГц. Завершите звонок или выберите встроенный микрофон Mac в настройках приложения для звонков.\n");
        else
            fprintf(stderr, "Перед запуском выберите физические стереодинамики, наушники или ЦАП 44,1–96 кГц.\n");
        return 8;
    }
    if (canceled(live)) return 0;
    xpc_connection_t bridge = nullptr;
    auto s = connectBridge(live, bridge);
    if (canceled(live)) return 0;
    if (!s) {
        fprintf(stderr, "Не удалось подключить Player к local.haleq.client. Проверьте службу и подпись.\n");
        return 3;
    }
    for (int i = 0; i < 100 && !s->driver.load() && !disconnected.load(); ++i) {
        if (canceled(live)) return 0;
        usleep(50000);
    }
    if (disconnected.load() || !s->driver.load()) {
        fprintf(stderr, "Bridge доступен, но HAL-драйвер не присоединился. Перезапустите Mac после установки.\n");
        return 3;
    }
    if (!live)
        printf("Overtone → %s  ·  %.0f Гц  ·  входов у EQ: 0  ·  связь с драйвером есть.\n",
               name(dest).c_str(), rate);
    if (probeOnly) return 0;
    renderer.ring = s;
    renderer.reopen(rate);
    if (live) {
        live->publish();
        if (live->pending) return 9;
    }
    Output out;
    uint64_t wakeTolerance = 0;
    auto armWakeGate = [&] {
        // Sample in reverse order here for an upper bound on elapsed sleep.
        const auto awake = mach_absolute_time();
        wakeGate.arm(BluetoothWakeGate::slept(mach_continuous_time(), awake), wakeTolerance);
    };
    if (live && bluetooth) {
        mach_timebase_info_data_t timebase{};
        if (mach_timebase_info(&timebase) || !timebase.numer || !timebase.denom) return 4;
        wakeTolerance = 250'000'000ULL * timebase.denom / timebase.numer;
        armWakeGate();
    }
    silentProbe.store(true, std::memory_order_release);
    if (!out.start(dest)) return 4;
    for (int i = 0; i < 50 && callbacks.load() < 2; ++i) {
        if (canceled(live)) return 0;
        usleep(50000);
    }
    auto healthy = [&]() {
        return !invalidBuffers.load() && !disconnected.load() && s->driver.load() &&
               out.boundTo(dest) && uid(dest) == old && rateFor(dest) == renderer.rate &&
               get<UInt32>(dest, kAudioDevicePropertyDeviceIsAlive) &&
               (!bluetooth || (isBluetooth(dest) && channels(dest, kAudioObjectPropertyScopeOutput) == 2));
    };
    if (callbacks.load() < 2 || !healthy() || current() != dest) {
        fprintf(stderr, "Не удалось проверить физический выход. Маршрут не изменён.\n");
        return 4;
    }
    Terminal tty;
    if (canceled(live)) return 0;
    if ((!live && !tty.start()) || !saveRoute(old)) {
        fprintf(stderr, "Не удалось запустить тест или сохранить исходный выход.\n");
        return 5;
    }
    if (canceled(live)) return 0;
    if (live) live->publish();
    if (!healthy() || current() != dest || wakeGate.needsProbe(sleepTime)) return 4;
    const uint32_t drops = s->drops.load();
    s->hardwareVolume.store(0);
    s->player.store(1);
    struct PlayerLease {
        Ring *ring;
        xpc_connection_t bridge;
        ~PlayerLease() {
            ring->player.store(0);
            ring->hardwareVolume.store(0);
            publishRoute(bridge, "");
        }
    } lease{s, bridge};
    auto suspended = [] { return wakeGate.needsProbe(sleepTime); };
    VolumeControls controls(suspended);
    session.eq = eq;
    if (live && controls.beforeSwitch(dest, old, session.before)) session.handoff = Handoff::starting;
    if (suspended()) return 4;
    if (!selectOutput(eq, testUID, dest, old)) {
        fprintf(stderr, "Не удалось выбрать Overtone.\n");
        return 5;
    }
    if (canceled(live)) return 0;
    if (!live) {
        if (!healthy() || !s->player.load() || current() != eq) return 6;
        puts("Включите музыку или нажмите T для теста. Пробел — EQ вкл/выкл. Перед выходом (Q или Esc) поставьте музыку на паузу и уменьшите громкость.");
        puts("Тест: 8 пар сигналов. При EQ ON второй, высокий звук заметно тише.");
    }
    Output generator;
    BluetoothWait wait;
    VolumeLink volume;
    bool announce = true, firstStart = true, graceful = false, reportedTest = false;
    auto syncVolume = [&]() {
        if (!volume.active() || volume.sync(controls, suspended)) return true;
        s->hardwareVolume.store(0);
        session.handoff = Handoff::unknown;
        return !live || emit("VOLUME SOFTWARE\n");
    };
    uint32_t last = callbacks.load();
    auto nextCheck = Clock::now(), lastCallback = nextCheck, lastRoute = nextCheck;
    while (!stopping) {
        if (generator.unit && test.done.load()) generator.stop();
        if (live && reportedTest != bool(generator.unit)) {
            reportedTest = bool(generator.unit);
            if (!emit(reportedTest ? "TEST ON\n" : "TEST OFF\n")) return 0;
        }
        auto now = Clock::now();
        if (now >= nextCheck) {
            nextCheck = now + (volume.active() ? 50ms : 125ms);
            const auto output = current();
            const auto route = classifyDefault(eq, testUID, output, uid(output));
            if (route != DefaultRoute::same) session.handoff = Handoff::unknown;
            if (route == DefaultRoute::switched) {
                if (live) live->switched = true;
                else puts("\nСистемный выход изменён вручную или системой. Тест завершён.");
                break;
            }
            const auto counter = callbacks.load();
            if (counter != last) lastCallback = now;
            last = counter;
            // While macOS rebuilds Bluetooth devices the default may briefly
            // be unknown. Go silent immediately and bound this grace period.
            const bool woke = wakeGate.needsProbe(sleepTime);
            // No confirmed link exists until the first READY. Do not treat
            // a louder post-sleep value as the initial level.
            if (woke && firstStart) return 6;
            if (route == DefaultRoute::same || woke) lastRoute = now;
            const bool transient = live && bluetooth && route == DefaultRoute::unknown && now - lastRoute < 1s;
            if ((!transient && route != DefaultRoute::same) || disconnected.load() ||
                !s->driver.load() || !s->player.load()) return 6;
            if (woke || transient || wait.active() || !healthy() || now - lastCallback > 1500ms) {
                if (!live || !bluetooth) {
                    fprintf(stderr, "\nИзменился формат, пропала связь или отключён выход. Останавливаю EQ.\n");
                    return 6;
                }
                session.handoff = Handoff::unknown;
                const bool wasWaiting = wait.active();
                // Invalidate even a partially warmed unit. Re-arm only after
                // its callbacks have stopped and queued pre-sleep audio is gone.
                if (!wait.poll(out, generator, old, eq, dest, !transient && !woke,
                               volume.active() ? &controls : nullptr)) return 0;
                if (woke) armWakeGate();
                if (wait.active()) {
                    if (!wasWaiting) {
                        s->hardwareVolume.store(0);
                        publishRoute(bridge, "");
                    }
                    nextCheck = Clock::now() + 250ms;
                    continue;
                }
                lastCallback = Clock::now();
                announce = true;
            }
            if (announce) {
                // Select Overtone first: macOS can restore a cached virtual
                // level during the switch. It must never reach the device.
                const bool relinking = !firstStart && volume.active();
                auto candidate = volume;
                const bool linked = live && (firstStart || relinking) &&
                    controls.prepare(dest, eq, old) && candidate.bind(controls);
                if (suspended()) continue;
                // Losing a previously working hardware link on reconnect
                // must not open the silent probe at an unverified level.
                if (relinking && !linked) return 6;
                if (!healthy() || current() != eq || uid(eq) != testUID || stopping || !s->player.load()) continue;
                if (suspended()) continue;
                volume = linked ? candidate : VolumeLink{};
                session.handoff = linked ? Handoff::linked : Handoff::unknown;
                s->hardwareVolume.store(linked);
                renderer.reopen(renderer.rate);
                silentProbe.store(false, std::memory_order_release);
                publishRoute(bridge, name(dest));
                if (live && !emit(linked ? "VOLUME LINKED\n" : "VOLUME SOFTWARE\n")) return 0;
                // Announce explicit test control before READY. Older players
                // only accept a toggle and never send a test state.
                if (live && firstStart && !emit("TEST OFF\n")) return 0;
                if (live && !emit("READY\n")) return 0;
                firstStart = announce = false;
            } else if (!syncVolume()) break;
            const auto meterPeak = renderer.peak.load(std::memory_order_relaxed);
            if (live && live->takeMeterTick(now, meterPeak)) {
                char line[128];
                const double peak = std::min<uint32_t>(1000, meterPeak) / 1000.0;
                std::snprintf(line, sizeof(line), "METER %.3f %u %u %u\n", peak,
                              renderer.blocks.load(), renderer.underruns.load(), s->drops.load()-drops);
                if (!emit(line, true)) break;
            } else if (!live) {
                printf("\r%-15s   OUT %3u%%   блоки %u   паузы %u   потери %u    ",
                       renderer.enabled.load() ? "EQ ON  -18 dB" : "EQ OFF",
                       (renderer.peak.load()+5)/10, renderer.blocks.load(),
                       renderer.underruns.load(), s->drops.load()-drops);
                fflush(stdout);
            }
        }
        bool toggle = false;
        const int timeout = watchdogTimeout(nextCheck - Clock::now());
        if (live) {
            if (!live->pump(live->pending ? 8 : timeout)) {
                graceful = live->quit && !live->eof && !live->failed;
                break;
            }
            live->publish();
            // Consume even while waiting. Never replay a tone on reconnect.
            toggle = live->consumeTestChange(bool(generator.unit)) && !wait.active() && !announce;
        } else {
            pollfd p{STDIN_FILENO, POLLIN, 0};
            int n = poll(&p, 1, timeout);
            if (n < 0 && errno != EINTR) break;
            if (n > 0) {
                char key = 0;
                if (!(p.revents & POLLIN) || read(0, &key, 1) != 1) break;
                if (key == 'q' || key == 'Q' || key == 27) {
                    session.handoff = Handoff::paused;
                    break;
                }
                if (key == ' ') renderer.enabled.store(!renderer.enabled.load());
                toggle = key == 't' || key == 'T';
            }
        }
        if (toggle && !stopping) {
            if (generator.unit) generator.stop();
            else {
                test.prepare();
                if (current() != eq || uid(eq) != testUID || !generator.start(eq, &test)) {
                    generator.stop();
                    fprintf(stderr, "\nСигнал не запустился. Можно проверить через обычную музыку.\n");
                }
            }
        }
    }
    // A normal stop hands back the same physical level. Smooth only the
    // filter and preamp change, without modifying the profile or user gain.
    if (graceful && !wait.active() && !announce && !stopping && current() == eq && uid(eq) == testUID &&
        healthy() && !wakeGate.needsProbe(sleepTime)) {
        generator.stop();
        renderer.beginRelease();
        const auto deadline = Clock::now() + 1400ms;
        while (!stopping && !disconnected.load() && s->player.load() &&
               current() == eq && uid(eq) == testUID && healthy() && !wakeGate.needsProbe(sleepTime) &&
               Clock::now() < deadline) {
            // Also catch a final volume key immediately before Stop or ⌘Q.
            if (volume.active() && !volume.sync(controls, suspended)) {
                session.handoff = Handoff::unknown;
                s->hardwareVolume.store(0);
            }
            if (renderer.releaseFinished()) break;
            usleep(25000);
        }
    }
    if (graceful && live->paused && !stopping && !disconnected.load() && !wait.active())
        session.handoff = Handoff::paused;
    if (wakeGate.needsProbe(sleepTime)) session.handoff = Handoff::unknown;
    if (!live) puts("");
    return 0;
}

int finish(int code, Live *live) {
    if (!live) return code;
    switch (code) {
        case 0:
            if (live->switched) emit("STOP\n");
            break;
        case 1: emit("ERROR Закройте второй экземпляр Overtone и проверьте доступ к журналу выхода.\n"); break;
        case 2: emit("ERROR Не найден стереодрайвер Overtone 48 кГц. Проверьте установку.\n"); break;
        case 3: emit("ERROR Нет связи с драйвером Overtone. Закройте другие копии Overtone и проверьте службу Bridge и соответствие версий через bash check.sh.\n"); break;
        case 4: emit("ERROR Не удалось запустить выбранный физический выход.\n"); break;
        case 5: emit("ERROR Не удалось сохранить выход или переключить его на Overtone.\n"); break;
        case 6: emit("ERROR Изменился формат или потеряна связь с аудиоустройством.\n"); break;
        case 7: emit("ERROR Выберите физический выход в Системных настройках → Звук.\n"); break;
        case 8: emit("ERROR Выберите физический стереовыход с частотой 44,1–96 кГц.\n"); break;
        case 9: emit("ERROR Не получены корректные параметры эквалайзера.\n"); break;
        case 10: emit("ERROR Выход сменился при запуске. Проверьте профиль и включите EQ ещё раз.\n"); break;
        default: emit("ERROR Не удалось запустить эквалайзер.\n"); break;
    }
    return code;
}
} // namespace

int main(int argc, char **argv) {
    const std::string command = argc == 2 ? argv[1] : "";
    if (command == "list") { showDevices(); return 0; }
    if (command != "run" && command != "recover" && command != "recover-linked" && command != "check" && command != "live") {
        fprintf(stderr, "Player run | live | check | list | recover\n");
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    Live control;
    Live *live = command == "live" ? &control : nullptr;
    if (live && isatty(STDIN_FILENO)) {
        emit("ERROR Для интерактивного теста в Terminal используйте Player run.\n");
        return 1;
    }
    if (live && getuid() == 0) {
        emit("ERROR Запустите приложение от имени обычного пользователя.\n");
        return 1;
    }
    if (!lockJournal()) return finish(1, live);
    if (command == "recover") return recover(false) ? 0 : 1;
    if (command == "recover-linked") {
        const char *expected = std::getenv("HALEQ_EXPECTED_UID");
        const char *expectedID = std::getenv("HALEQ_EXPECTED_EQ_ID");
        const auto eq = find(testUID);
        if (!expected || !expectedID || !eq || std::to_string(eq) != expectedID) return 1;
        return recover(true, {Handoff::linked, eq}, expected) ? 0 : 1;
    }
    SessionRoute session;
    if (command == "check") { showDevices(); return run(true, session); }
    if (!live && (!isatty(0) || !isatty(1) || getuid() == 0)) {
        fprintf(stderr, "Запустите тест в Terminal от имени текущего пользователя.\n");
        return 1;
    }
    signal(SIGINT, signalStop);
    signal(SIGTERM, signalStop);
    signal(SIGHUP, signalStop);
    signal(SIGTSTP, signalStop);
    if (live && !live->begin()) return finish(live->failed ? 9 : 0, live);
    if (!recover(live != nullptr)) return finish(7, live);
    int rc = run(false, session, live);
    if (live && live->failed) rc = 9;
    if (!recover(live != nullptr, session)) rc = 7;
    return finish(rc, live);
}
