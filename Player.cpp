// Native foreground test player. No input unit, device tap, or recording API.
#include <AudioUnit/AudioUnit.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <string>
#include <vector>
#include "Ring.h"
#include "TestSignal.h"

namespace {
using namespace heq;
constexpr auto systemID = kAudioObjectSystemObject;
constexpr auto outputKey = kAudioHardwarePropertyDefaultOutputDevice;
constexpr const char *testUID = "local.haleq.stereo";
volatile sig_atomic_t stopping = 0;
void signalStop(int) { stopping = 1; }
std::atomic<bool> disconnected{false};
std::atomic<Ring *> mapping{nullptr};
std::atomic<uint32_t> callbacks{0}, invalidBuffers{0};
Renderer renderer;
TestSignal test;

AudioObjectPropertyAddress prop(UInt32 key, UInt32 scope = kAudioObjectPropertyScopeGlobal) {
    return {key, scope, kAudioObjectPropertyElementMain};
}
template <typename T>
T get(AudioObjectID obj, UInt32 key) {
    T value{};
    UInt32 size = sizeof(T);
    auto addr = prop(key);
    if (!obj || AudioObjectGetPropertyData(obj, &addr, 0, nullptr, &size, &value) ||
        size != sizeof(T)) return T{};
    return value;
}
std::string stringFor(AudioObjectID id, UInt32 key) {
    auto s = get<CFStringRef>(id, key);
    if (!s) return {};
    char text[2048] = {};
    bool ok = CFStringGetCString(s, text, sizeof(text), kCFStringEncodingUTF8);
    CFRelease(s);
    return ok ? std::string(text) : std::string();
}
std::string uid(AudioDeviceID d) { return stringFor(d, kAudioDevicePropertyDeviceUID); }
std::string name(AudioDeviceID d) { return stringFor(d, kAudioObjectPropertyName); }
AudioDeviceID current() { return get<AudioDeviceID>(systemID, outputKey); }
Float64 rateFor(AudioDeviceID d) { return get<Float64>(d, kAudioDevicePropertyNominalSampleRate); }

std::vector<AudioDeviceID> devices() {
    auto addr = prop(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(systemID, &addr, 0, nullptr, &size) || !size ||
        size % sizeof(AudioDeviceID)) return {};
    std::vector<AudioDeviceID> result(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(systemID, &addr, 0, nullptr, &size, result.data())) return {};
    result.resize(size / sizeof(AudioDeviceID));
    return result;
}
AudioDeviceID find(const std::string &u) {
    if (!u.empty()) for (auto id : devices()) if (uid(id) == u) return id;
    return 0;
}
int channels(AudioDeviceID d, UInt32 scope) {
    auto addr = prop(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(d, &addr, 0, nullptr, &size)) return -1;
    if (!size) return 0;
    std::vector<uint8_t> memory(size);
    auto list = reinterpret_cast<AudioBufferList *>(memory.data());
    if (AudioObjectGetPropertyData(d, &addr, 0, nullptr, &size, list) ||
        size < offsetof(AudioBufferList, mBuffers) ||
        list->mNumberBuffers > (size - offsetof(AudioBufferList, mBuffers)) / sizeof(AudioBuffer)) return -1;
    int count = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) count += list->mBuffers[i].mNumberChannels;
    return count;
}
bool selectOutput(AudioDeviceID id) {
    auto addr = prop(outputKey);
    if (!id || AudioObjectSetPropertyData(systemID, &addr, 0, nullptr, sizeof(id), &id)) return false;
    for (int n = 0; n < 40; ++n) {
        if (current() == id) return true;
        usleep(50000);
    }
    return false;
}
void showDevices() {
    auto selected = current();
    for (auto d : devices()) {
        int out = channels(d, kAudioObjectPropertyScopeOutput);
        if (out <= 0) continue;
        printf(" %s %s   %.0f Hz  OUT %d  IN %d%s\n", d == selected ? "*" : " ",
               name(d).c_str(), rateFor(d), out, channels(d, kAudioObjectPropertyScopeInput),
               uid(d) == testUID ? "  [HAL EQ]" : "");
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
        fprintf(stderr, "Закройте другой экземпляр HAL EQ или проверьте права на ~/.local.haleq.route.\n");
        return false;
    }
    return true;
}
bool saveRoute(const std::string &u) {
    return !u.empty() && u != testUID && u.size() < 2048 &&
        ftruncate(journal, 0) == 0 &&
        pwrite(journal, u.data(), u.size(), 0) == ssize_t(u.size()) && fsync(journal) == 0;
}
bool recover() {
    char buf[2048] = {};
    auto n = pread(journal, buf, sizeof(buf)-1, 0);
    if (n < 0) return false;
    std::string now;
    for (int i = 0; i < 20 && now.empty(); ++i) {
        now = uid(current());
        if (now.empty()) usleep(50000);
    }
    if (now.empty()) return false;
    if (now == testUID) {
        auto old = find(buf);
        if (!old || uid(old) == testUID || !selectOutput(old)) {
            fprintf(stderr, "Выберите физический выход в Системных настройках → Звук → Выход.\n");
            return false;
        }
        printf("Восстановлен выход «%s».\n", name(old).c_str());
    }
    return !n || ftruncate(journal, 0) == 0;
}

Ring *connectBridge() {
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
    if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 5*NSEC_PER_SEC))) return nullptr;
    dispatch_release(ready);
    return mapping.load();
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
    if (context) {
        static_cast<TestSignal *>(context)->render(samples, n);
        return noErr;
    }
    renderer.render(samples, n);
    callbacks.fetch_add(1, std::memory_order_relaxed);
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
        if (!set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, UInt32(0), "Disable input") ||
            !set(kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, UInt32(1), "Enable output") ||
            !set(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, d, "Bind output")) return false;
        UInt32 input = 1, size = sizeof(input);
        if (!check(AudioUnitGetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input,
                                        1, &input, &size), "Check input") || input != 0) return false;
        AudioStreamBasicDescription fmt{signal ? 48000.0 : renderer.rate, kAudioFormatLinearPCM,
            kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0};
        AURenderCallbackStruct cb{callback, signal};
        return set(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, fmt, "Stereo format") &&
               set(kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, cb, "Callback") &&
               check(AudioUnitInitialize(unit), "Initialize output") &&
               check(AudioOutputUnitStart(unit), "Start output");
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

int run(bool probeOnly) {
    AudioDeviceID dest = current(), eq = find(testUID);
    std::string old = uid(dest);
    if (!eq || channels(eq, kAudioObjectPropertyScopeInput) != 0 ||
        channels(eq, kAudioObjectPropertyScopeOutput) != 2 || rateFor(eq) != 48000) {
        fprintf(stderr, "Нужен HAL EQ Test с 0 входов, 2 выхода, 48 кГц. Проверьте установку и перезапуск Core Audio.\n");
        return 2;
    }
    auto type = get<UInt32>(dest, kAudioDevicePropertyTransportType);
    double rate = rateFor(dest);
    if (!dest || old.empty() || dest == eq || !type || type == kAudioDeviceTransportTypeVirtual ||
        type == kAudioDeviceTransportTypeAggregate || channels(dest, kAudioObjectPropertyScopeOutput) != 2 ||
        !(rate >= 44100 && rate <= 96000)) {
        fprintf(stderr, "Перед запуском выберите физические стереодинамики или ЦАП 44,1–96 кГц.\n");
        return 2;
    }
    auto s = connectBridge();
    if (!s) {
        fprintf(stderr, "Не удалось подключить Player к local.haleq.client. Проверьте службу и подпись.\n");
        return 3;
    }
    for (int i = 0; i < 50 && !s->driver.load() && !disconnected.load(); ++i) usleep(100000);
    if (disconnected.load() || !s->driver.load()) {
        fprintf(stderr, "Bridge доступен, но HAL-драйвер не присоединился. Перезапустите Mac после установки.\n");
        return 3;
    }
    printf("HAL EQ Test → %s  ·  %.0f Гц  ·  входов у EQ: 0  ·  связь с драйвером есть.\n",
           name(dest).c_str(), rate);
    if (probeOnly) return 0;
    renderer.rate = rate;
    renderer.ring = s;
    s->read.store(s->written.load());
    Output out;
    if (!out.start(dest)) return 4;
    for (int i = 0; i < 50 && callbacks.load() < 2; ++i) usleep(50000);
    if (callbacks.load() < 2 || invalidBuffers.load() || disconnected.load() ||
        uid(current()) != old || !out.boundTo(dest) || !s->driver.load()) {
        fprintf(stderr, "Не удалось проверить физический выход. Маршрут не изменён.\n");
        return 4;
    }
    Terminal tty;
    if (!tty.start() || stopping || !saveRoute(old)) {
        fprintf(stderr, "Не удалось запустить тест или сохранить исходный выход.\n");
        return 5;
    }
    uint32_t drops = s->drops.load();
    s->player.store(1);
    if (!selectOutput(eq)) {
        s->player.store(0);
        fprintf(stderr, "Не удалось выбрать HAL EQ Test.\n");
        return 5;
    }
    Output generator;
    puts("Включите музыку или нажмите T для теста. Пробел — EQ вкл/выкл. Q или Esc — выход.");
    puts("Тест: 8 пар сигналов. При EQ ON второй, высокий звук заметно тише.");
    uint32_t last = callbacks.load();
    unsigned stalled = 0;
    int result = 0;
    while (!stopping) {
        if (disconnected.load() || !s->driver.load() || !s->player.load() ||
            invalidBuffers.load() || !out.boundTo(dest) || uid(dest) != old || rateFor(dest) != rate ||
            !get<UInt32>(dest, kAudioDevicePropertyDeviceIsAlive) || stalled >= 12) {
            fprintf(stderr, "\nИзменился формат, пропала связь или отключён выход. Останавливаю EQ.\n");
            result = 6;
            break;
        }
        if (current() != eq) {
            puts("\nСистемный выход изменён вручную или системой. Тест завершён.");
            break;
        }
        if (generator.unit && test.done.load()) generator.stop();
        auto now = callbacks.load();
        stalled = now == last ? stalled + 1 : 0;
        last = now;
        printf("\r%-15s   OUT %3u%%   блоки %u   паузы %u   потери %u    ",
               renderer.enabled.load() ? "EQ ON  -18 dB" : "EQ OFF",
               (renderer.peak.load()+5)/10, renderer.blocks.load(),
               renderer.underruns.load(), s->drops.load()-drops);
        fflush(stdout);
        pollfd p{STDIN_FILENO, POLLIN, 0};
        int n = poll(&p, 1, 125);
        if (n < 0 && errno != EINTR) break;
        if (n > 0) {
            char key = 0;
            if (!(p.revents & POLLIN) || read(0, &key, 1) != 1 ||
                key == 'q' || key == 'Q' || key == 27) break;
            if (key == ' ') renderer.enabled.store(!renderer.enabled.load());
            if (key == 't' || key == 'T') {
                if (generator.unit) generator.stop();
                else {
                    test.prepare();
                    if (!generator.start(eq, &test)) {
                        generator.stop();
                        fprintf(stderr, "\nСигнал не запустился. Можно проверить через обычную музыку.\n");
                    }
                }
            }
        }
    }
    generator.stop();
    s->player.store(0);
    puts("");
    return result;
}
} // namespace

int main(int argc, char **argv) {
    const std::string command = argc == 2 ? argv[1] : "";
    if (command == "list") { showDevices(); return 0; }
    if (command != "run" && command != "recover" && command != "check") {
        fprintf(stderr, "Player run | check | list | recover\n");
        return 1;
    }
    if (!lockJournal()) return 1;
    if (command == "recover") return recover() ? 0 : 1;
    if (command == "check") { showDevices(); return run(true); }
    if (!isatty(0) || !isatty(1) || getuid() == 0) {
        fprintf(stderr, "Запустите тест в Terminal от имени текущего пользователя.\n");
        return 1;
    }
    if (!recover()) return 1;
    signal(SIGINT, signalStop);
    signal(SIGTERM, signalStop);
    signal(SIGHUP, signalStop);
    signal(SIGTSTP, signalStop);
    signal(SIGPIPE, SIG_IGN);
    int rc = run(false);
    return recover() ? rc : 7;
}
