// 按键后台：读取鼠标、替换已设置的按键、通过虚拟设备发送快捷键。
//
// 只有设置了规则的鼠标会被独占。移动、左右键等其余事件原样转发。
// 程序退出或异常终止时，内核会立即解除独占，鼠标恢复原样。
#include "common.h"
#include "config.h"
#include "gestures.h"
#include "hidpp.h"
#include <linux/uinput.h>
#include <sys/ioctl.h>

#define VIRTUAL "mouselogi/virtual"
#define LEARN_TIME 12
#define SETTLE_TIME 0.7
#define BITS(max) (((max) + 8) / 8)
enum { MAX_MICE = 32, MAX_SESSIONS = 8, MAX_CLIENTS = 8, MAX_NODES = 1024, MAX_FRAME = 256 };

typedef struct {
    int fd, node, source, output;
    char id[13], name[128], raw_name[UINPUT_MAX_NAME_SIZE], hid[PATH_MAX];
    struct input_id info;
    uint8_t keys[BITS(KEY_MAX)], axes[BITS(REL_MAX)], held[BITS(KEY_MAX)];
    bool pointer, grabbed, dead;
    double output_at;
    struct { uint16_t code; int button; } taken[16];  // button 为 -1 时只吞掉松开事件。
    int taken_count, partial[2];
    struct input_event frame[MAX_FRAME];
    int frame_count;
    uint32_t scan;
} Mouse;

typedef struct { bool on; int fd; } Client;

static Mouse *mice[MAX_MICE];
static Session *sessions[MAX_SESSIONS], *retired[MAX_SESSIONS];
static Client clients[MAX_CLIENTS];
static ino_t ignored[MAX_NODES];
static Config config;
static Gestures gestures;
static Point position;
static char config_error[256];
static const char *blocked, *send_error, *only;
static bool paused, denied;
static volatile sig_atomic_t running = 1;
static int keyboard = -1, wheel = -1, server = -1, events[2], learner = -1, next_source = 1;
static double learn_until;
static struct stat config_stamp;
static bool config_missing;

static bool has(const uint8_t *bits, int n) { return bits[n / 8] >> (n % 8) & 1; }
static void set(uint8_t *bits, int n, bool on)
{
    if (on) bits[n / 8] |= (uint8_t)(1 << n % 8);
    else bits[n / 8] &= (uint8_t)~(1 << n % 8);
}

// ---- 输出 ----
static void put(struct input_event *out, int *count, int type, int code, int value)
{
    out[(*count)++] = (struct input_event){.type = (uint16_t)type, .code = (uint16_t)code, .value = value};
}

static bool emit(int fd, const struct input_event *data, int count)
{
    ssize_t size = (ssize_t)((size_t)count * sizeof *data);
    return fd >= 0 && write(fd, data, (size_t)size) == size;
}

static int create_device(const char *name, const struct input_id *id, const uint8_t *key_bits, const uint8_t *rel_bits)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    struct uinput_setup setup = {.id = *id};
    snprintf(setup.name, sizeof setup.name, "%s", name);
    bool ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) >= 0 && ioctl(fd, UI_SET_PHYS, VIRTUAL) >= 0;
    for (int i = 1; i <= KEY_MAX && ok; ++i) if (has(key_bits, i)) ok = ioctl(fd, UI_SET_KEYBIT, i) >= 0;
    if (rel_bits && ok) ok = ioctl(fd, UI_SET_EVBIT, EV_REL) >= 0;
    for (int i = 0; rel_bits && i <= REL_MAX && ok; ++i) if (has(rel_bits, i)) ok = ioctl(fd, UI_SET_RELBIT, i) >= 0;
    if (ok && ioctl(fd, UI_DEV_SETUP, &setup) >= 0 && ioctl(fd, UI_DEV_CREATE) >= 0) return fd;
    close(fd);
    return -1;
}

static void open_outputs(void)
{
    if (keyboard >= 0 && wheel >= 0) return;
    uint8_t key_bits[BITS(KEY_MAX)] = {0}, mouse_bits[BITS(KEY_MAX)] = {0}, rel_bits[BITS(REL_MAX)] = {0};
    static const int axes[] = {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES};
    struct input_id id = {.bustype = BUS_USB, .vendor = 1, .product = 1, .version = 1};
    for (int i = 0; i < COUNT(keys); ++i) set(key_bits, keys[i].value, true);
    for (int i = 0; i < COUNT(modifiers); ++i) set(key_bits, modifiers[i].value, true);
    for (int i = 0; i < COUNT(axes); ++i) set(rel_bits, axes[i], true);
    set(mouse_bits, BTN_LEFT, true);
    set(mouse_bits, BTN_RIGHT, true);
    if (keyboard < 0) keyboard = create_device("MouseLogi Keyboard", &id, key_bits, NULL);
    if (wheel < 0) wheel = create_device("MouseLogi Wheel", &id, mouse_bits, rel_bits);
}

static void send_shortcut(const Shortcut *s)
{
    struct input_event data[64];
    int count = 0;
    bool ok = true;
    if (s->kind == NOTES) launch_app("--notes", "--toggle");
    else if (s->kind == WHEEL) {
        int sign = s->wheel == WHEEL_UP || s->wheel == WHEEL_RIGHT ? 1 : -1;
        bool vertical = s->wheel <= WHEEL_DOWN;
        put(data, &count, EV_REL, vertical ? REL_WHEEL : REL_HWHEEL, sign);
        put(data, &count, EV_REL, vertical ? REL_WHEEL_HI_RES : REL_HWHEEL_HI_RES, sign * 120);
        put(data, &count, EV_SYN, SYN_REPORT, 0);
        ok = emit(wheel, data, count);
    } else if (s->kind == KEYS) {
        for (int i = 0; i < s->count * 2; ++i) {
            put(data, &count, EV_KEY, s->keys[i < s->count ? i : s->count * 2 - 1 - i], i < s->count);
            put(data, &count, EV_SYN, SYN_REPORT, 0);
        }
        ok = emit(keyboard, data, count);
    }
    send_error = ok ? NULL : "快捷键发送失败";
}

static void native_click(int source, int code)
{
    struct input_event data[4];
    int count = 0;
    for (int value = 1; value >= 0; --value) {
        put(data, &count, EV_KEY, code, value);
        put(data, &count, EV_SYN, SYN_REPORT, 0);
    }
    for (int i = 0; i < MAX_MICE; ++i) if (mice[i] && mice[i]->source == source) emit(mice[i]->output, data, count);
}

// ---- 设备 ----
static void device_id(Mouse *m, const char *unique)
{
    int parts[6];
    char tail;
    if (strlen(unique) == 17 && sscanf(unique, "%2x:%2x:%2x:%2x:%2x:%2x%c", (unsigned *)&parts[0], (unsigned *)&parts[1],
            (unsigned *)&parts[2], (unsigned *)&parts[3], (unsigned *)&parts[4], (unsigned *)&parts[5], &tail) == 6) {
        for (int i = 0; i < 6; ++i) snprintf(m->id + i * 2, 3, "%02X", (unsigned)parts[i] & 0xFF);
        return;
    }
    char text[256];
    snprintf(text, sizeof text, "%04x:%04x:%s", m->info.vendor, m->info.product, *unique ? unique : m->raw_name);
    uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)text; *p;) {
        // 按字符而不是字节计算，与之前保存的鼠标 ID 保持一致。
        uint32_t c = *p++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3F >> more;
        while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
        hash = (hash ^ c) * 1099511628211ULL;
    }
    snprintf(m->id, sizeof m->id, "%012llX", (unsigned long long)(hash & 0xFFFFFFFFFFFFULL));
}

static void remove_text(char *text, const char *part)
{
    for (char *p; (p = strstr(text, part));) memmove(p, p + strlen(part), strlen(p + strlen(part)) + 1);
}

static void display_name(Mouse *m)
{
    if (!valid_utf8(m->raw_name, strlen(m->raw_name)))
        for (char *p = m->raw_name; *p; ++p) if (*p & 0x80) *p = '?';
    snprintf(m->name, sizeof m->name, "%s", m->raw_name);
    remove_text(m->name, "®");
    remove_text(m->name, "™");
    size_t n = strcspn(m->name, " ");
    if (n && m->name[n] && !strncmp(m->name, m->name + n + 1, n) && (m->name[n * 2 + 1] == ' ' || !m->name[n * 2 + 1]))
        memmove(m->name, m->name + n + 1, strlen(m->name + n + 1) + 1);
}

// 返回 1 已打开，0 不是需要的设备，-1 暂时打不开。
static int open_mouse(const char *path, int node)
{
    int slot = 0;
    while (slot < MAX_MICE && mice[slot]) ++slot;
    if (slot == MAX_MICE) return 0;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        denied |= errno == EACCES || errno == EPERM;
        return -1;
    }
    Mouse *m = calloc(1, sizeof *m);
    uint8_t absolute[BITS(ABS_MAX)] = {0}, properties[BITS(INPUT_PROP_MAX)] = {0};
    char link[64], folder[PATH_MAX], phys[128] = "", unique[128] = "";
    snprintf(link, sizeof link, "/sys/class/input/event%d/device", node);
    if (!m || !realpath(link, folder) || ioctl(fd, EVIOCGID, &m->info) < 0 ||
        ioctl(fd, EVIOCGNAME(sizeof m->raw_name - 1), m->raw_name) < 0) {
        free(m);
        close(fd);
        return -1;
    }
    ioctl(fd, EVIOCGPHYS(sizeof phys - 1), phys);
    ioctl(fd, EVIOCGUNIQ(sizeof unique - 1), unique);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof m->keys), m->keys);
    ioctl(fd, EVIOCGBIT(EV_REL, sizeof m->axes), m->axes);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absolute), absolute);
    ioctl(fd, EVIOCGPROP(sizeof properties), properties);
    m->pointer = has(m->keys, BTN_LEFT) && has(m->axes, REL_X);
    bool any = false;
    for (int i = 0; i < COUNT(m->keys); ++i) any |= m->keys[i] != 0;
    bool virtual = !strncmp(folder, "/sys/devices/virtual/input/", 27) || !strcmp(phys, VIRTUAL);
    bool wanted = only || (!virtual && (m->info.bustype == BUS_USB || m->info.bustype == BUS_BLUETOOTH));
    wanted = wanted && !has(properties, INPUT_PROP_POINTING_STICK) && !has(properties, INPUT_PROP_BUTTONPAD) &&
             !has(properties, INPUT_PROP_DIRECT) && !has(absolute, ABS_X) && !has(absolute, ABS_MT_POSITION_X);
    // 没有指针的节点可能是多媒体键附属节点。带字母键的是键盘，绝不监听。
    if (!m->pointer)
        wanted = wanted && !only && any && !has(m->keys, KEY_A) && !has(m->keys, KEY_ENTER) && !has(m->keys, KEY_SPACE);
    if (!wanted) {
        free(m);
        close(fd);
        return 0;
    }
    m->fd = fd;
    m->node = node;
    m->source = next_source++;
    m->output = -1;
    for (int i = 0; i < 2; ++i) {
        char *slash = strrchr(folder, '/');
        if (slash) *slash = 0;
    }
    snprintf(m->hid, sizeof m->hid, "%s", folder);
    device_id(m, unique);
    display_name(m);
    mice[slot] = m;
    return 1;
}

static void release_held(Mouse *m)
{
    struct input_event data[2];
    for (int code = 0; code <= KEY_MAX; ++code) {
        if (!has(m->held, code)) continue;
        int count = 0;
        put(data, &count, EV_KEY, code, 0);
        put(data, &count, EV_SYN, SYN_REPORT, 0);
        emit(m->output, data, count);
    }
    memset(m->held, 0, sizeof m->held);
}

static void close_output(Mouse *m)
{
    if (m->output < 0) return;
    release_held(m);
    close(m->output);
    m->output = -1;
}

static void drop_mouse(int slot)
{
    Mouse *m = mice[slot];
    mice[slot] = NULL;
    gestures_clear(&gestures, m->source);
    close_output(m);
    close(m->fd);
    free(m);
}

// 同一只鼠标可能有多个节点，只取第一个带指针的。
static Mouse *primary(const char *id)
{
    Mouse *best = NULL;
    for (int i = 0; i < MAX_MICE; ++i)
        if (mice[i] && mice[i]->pointer && !strcmp(mice[i]->id, id) && (!best || mice[i]->node < best->node))
            best = mice[i];
    return best;
}

static bool is_primary(const Mouse *m) { return m && m->pointer && primary(m->id) == m; }

static bool any_pressed(const Mouse *m)
{
    uint8_t state[BITS(KEY_MAX)] = {0};
    if (ioctl(m->fd, EVIOCGKEY(sizeof state), state) < 0) return true;
    for (int i = 0; i < COUNT(state); ++i) if (state[i]) return true;
    return false;
}

static bool wants_grab(const Mouse *m)
{
    if (paused || keyboard < 0 || wheel < 0 || !primary(m->id)) return false;
    for (int i = 0; i < config.count; ++i) {
        const Rule *r = &config.rules[i];
        bool media = r->button >= MEDIA_BASE && r->button < EXTRA_BASE;
        if (r->shortcut.kind && (!*r->device || !strcmp(r->device, m->id)) &&
            (media || (m->pointer && (r->button < CID_BASE || r->button >= EXTRA_BASE)))) return true;
    }
    return false;
}

static Session *find_session(const char *id)
{
    for (int i = 0; i < MAX_SESSIONS; ++i) if (sessions[i] && !strcmp(sessions[i]->device, id)) return sessions[i];
    return NULL;
}

static void reap_sessions(void)
{
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        if (!retired[i]) continue;
        pthread_mutex_lock(&retired[i]->lock);
        bool finished = retired[i]->finished;
        pthread_mutex_unlock(&retired[i]->lock);
        if (finished) { session_free(retired[i]); retired[i] = NULL; }
    }
}

// 规则、暂停状态或设备变化后，决定哪些鼠标需要接管。
static void update_devices(bool look_for_sessions)
{
    double now = seconds(CLOCK_MONOTONIC);
    blocked = keyboard < 0 || wheel < 0 ? "没有控制鼠标的权限，请安装 deb 安装包后重新登录" : NULL;
    bool pointer = false;
    for (int i = 0; i < MAX_MICE; ++i) pointer |= mice[i] && mice[i]->pointer;
    if (denied && !pointer) blocked = "没有读取鼠标的权限，请安装 deb 安装包后重新登录";
    for (int i = 0; i < MAX_MICE; ++i) {
        Mouse *m = mice[i];
        if (!m) continue;
        bool wanted = wants_grab(m);
        if (wanted && m->output < 0) {
            m->output = create_device(m->raw_name, &m->info, m->keys, m->pointer ? m->axes : NULL);
            m->output_at = now;
            if (m->output < 0) blocked = "无法创建虚拟鼠标";
        }
        // 先等桌面认出虚拟鼠标，再在没有按键按下时切换，避免卡键。
        if (wanted && m->output >= 0 && !m->grabbed && now - m->output_at >= SETTLE_TIME && !any_pressed(m)) {
            if (ioctl(m->fd, EVIOCGRAB, 1) == 0) m->grabbed = true;
            else if (errno == EBUSY) blocked = "鼠标正被另一个改键程序占用";
        } else if (!wanted && m->grabbed && !any_pressed(m)) {
            ioctl(m->fd, EVIOCGRAB, 0);
            m->grabbed = false;
            m->taken_count = 0;
            gestures_clear(&gestures, m->source);
        }
        if (!wanted && !m->grabbed) close_output(m);
        if (look_for_sessions && !only && is_primary(m) && m->info.vendor == 0x046D && !find_session(m->id)) {
            char path[64];
            for (int j = 0; j < MAX_SESSIONS; ++j)
                if (!sessions[j]) {
                    if (find_hidraw(m->hid, path))
                        sessions[j] = session_start(next_source++, m->id, path, events[1], open_hidraw);
                    break;
                }
        }
    }
    reap_sessions();
    for (int i = 0; i < MAX_SESSIONS; ++i) {
        Session *s = sessions[i];
        if (!s) continue;
        if (!primary(s->device)) {
            for (int j = 0; j < MAX_SESSIONS; ++j)
                if (!retired[j]) {
                    session_stop(s);
                    gestures_clear(&gestures, s->source);
                    retired[j] = s;
                    sessions[i] = NULL;
                    break;
                }
            continue;
        }
        CidSet wanted = {0};
        for (int j = 0; j < config.count && !paused; ++j) {
            const Rule *r = &config.rules[j];
            if (r->shortcut.kind && r->button >= CID_BASE && r->button < MEDIA_BASE &&
                (!*r->device || !strcmp(r->device, s->device))) cid_add(&wanted, (uint16_t)(r->button - CID_BASE));
        }
        session_configure(s, &wanted, learner >= 0, false);
    }
}

static void scan(bool force)
{
    static struct timespec stamp;
    static int countdown;
    struct stat info;
    bool changed = force || denied || stat("/dev/input", &info) ||
                   info.st_mtim.tv_sec != stamp.tv_sec || info.st_mtim.tv_nsec != stamp.tv_nsec;
    static bool retry;
    if (changed || retry) {
        uint8_t present[BITS(MAX_NODES)] = {0};
        DIR *list = opendir("/dev/input");
        if (!stat("/dev/input", &info)) stamp = info.st_mtim;
        denied = retry = false;
        for (struct dirent *entry; list && (entry = readdir(list));) {
            char path[PATH_MAX], tail;
            int node;
            struct stat file;
            if (sscanf(entry->d_name, "event%d%c", &node, &tail) != 1 || node < 0 || node >= MAX_NODES) continue;
            snprintf(path, sizeof path, "/dev/input/%s", entry->d_name);
            if ((only && strcmp(path, only)) || stat(path, &file)) continue;
            set(present, node, true);
            bool known = ignored[node] == file.st_ino;
            for (int i = 0; i < MAX_MICE; ++i) known |= mice[i] && mice[i]->node == node;
            if (known) continue;
            int result = open_mouse(path, node);
            ignored[node] = result == 0 ? file.st_ino : 0;
            retry |= result < 0;
        }
        if (list) closedir(list);
        for (int i = 0; i < MAX_MICE; ++i) if (mice[i] && !has(present, mice[i]->node)) drop_mouse(i);
        countdown = 3;  // hidraw 节点可能稍晚出现。
    }
    open_outputs();
    bool look = countdown > 0;
    if (look) --countdown;
    update_devices(look);
}

// ---- 按键 ----
static int current_apps(char apps[8][256])
{
    char path[PATH_MAX + 16], text[2048], link[64], target[PATH_MAX];
    int count = 0;
    if (!config.has_apps) return 0;
    snprintf(path, sizeof path, "%s/focus", g_runtime);
    if (slurp(path, text, sizeof text) < 0) return 0;
    char *line = text;
    for (int i = 0; line && count < 7; ++i) {
        char *end = strchr(line, '\n');
        if (end) *end = 0;
        if (!i) {
            int pid = atoi(line);
            snprintf(link, sizeof link, "/proc/%d/exe", pid);
            ssize_t n = pid > 0 ? readlink(link, target, sizeof target - 1) : -1;
            if (n > 0) {
                target[n] = 0;
                char *slash = strrchr(target, '/');
                snprintf(apps[count++], 256, "%.255s", app_name(slash ? slash + 1 : target));
            }
        } else if (*(line = app_name(line))) snprintf(apps[count++], 256, "%.255s", line);
        line = end ? end + 1 : NULL;
    }
    return count;
}

static void reply(int fd, const char *data, size_t size)
{
    struct timeval wait = {.tv_usec = 200000};
    for (int i = 0; i < MAX_CLIENTS; ++i) if (clients[i].on && clients[i].fd == fd) clients[i].on = false;
    fcntl(fd, F_SETFL, 0);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    if (size && send(fd, data, size, MSG_NOSIGNAL) < 0) {}
    close(fd);
}

static void end_learning(const char *answer)
{
    if (learner < 0) return;
    int fd = learner;
    learner = -1;
    reply(fd, answer, strlen(answer));
    update_devices(false);
}

static bool learned(int button, const char *id)
{
    char name[32], answer[96];
    if (learner < 0) return false;
    button_name(button, name);
    snprintf(answer, sizeof answer, "{\"button\": \"%s\", \"device\": \"%s\"}\n", name, id);
    end_learning(answer);
    return true;
}

static bool press(int source, const char *id, int button, int native)
{
    Shortcut bindings[ACTIONS], pair[ACTIONS];
    char apps[8][256];
    int count = current_apps(apps);
    bool bound = config_lookup(&config, id, apps, count, button, bindings);
    bool paired = button <= X2 && config_lookup(&config, id, apps, count, SIDE_PAIR, pair);
    return gesture_down(&gestures, source, button, bound, bindings, paired ? &pair[TAP] : NULL,
                        seconds(CLOCK_MONOTONIC), position, native);
}

static void on_cids(void)
{
    CidEvent event;
    while (read(events[0], &event, sizeof event) == sizeof event) {
        const Session *s = NULL;
        for (int i = 0; i < MAX_SESSIONS; ++i) if (sessions[i] && sessions[i]->source == event.source) s = sessions[i];
        if (!s) continue;
        int button = CID_BASE + event.cid;
        if (!event.down) gesture_up(&gestures, event.source, button, seconds(CLOCK_MONOTONIC), position);
        else if (!learned(button, s->device) && !paused) press(event.source, s->device, button, 0);
    }
}

static int button_of(const Mouse *m, int code)
{
    switch (code) {
    case BTN_SIDE: case BTN_BACK: return X1;
    case BTN_EXTRA: case BTN_FORWARD: return X2;
    case BTN_MIDDLE: return MIDDLE;
    }
    if (m->scan >> 16 == 0x0C && m->scan & 0xFFFF) return MEDIA_BASE + (int)(m->scan & 0xFFFF);
    if (code > BTN_BACK && code <= BTN_MOUSE + 15) return EXTRA_BASE + code;
    return -1;
}

// 返回 true 表示事件已处理，不再转发。
static bool on_key(Mouse *m, int code, int value)
{
    for (int i = 0; i < m->taken_count; ++i) {
        if (m->taken[i].code != code) continue;
        if (value == 0) {
            int button = m->taken[i].button;
            m->taken[i] = m->taken[--m->taken_count];
            if (button >= 0) gesture_up(&gestures, m->source, button, seconds(CLOCK_MONOTONIC), position);
        }
        return true;
    }
    if (value == 1) {
        int button = button_of(m, code), owner = -2;
        if (button >= 0) {
            if (learned(button, m->id)) {
                if (!m->grabbed) return true;
                owner = -1;
            } else if (m->grabbed && !paused && m->taken_count < COUNT(m->taken) &&
                       press(m->source, m->id, button, code)) owner = button;
        }
        if (owner != -2 && m->taken_count < COUNT(m->taken)) {
            m->taken[m->taken_count].code = (uint16_t)code;
            m->taken[m->taken_count++].button = owner;
            return true;
        }
        if (m->grabbed) set(m->held, code, true);
    } else if (value == 0) set(m->held, code, false);
    return false;
}

static bool on_wheel(Mouse *m, int code, int value)
{
    bool horizontal = code == REL_HWHEEL || code == REL_HWHEEL_HI_RES;
    int high = horizontal ? REL_HWHEEL_HI_RES : REL_WHEEL_HI_RES;
    int button = horizontal ? (value > 0 ? WHEEL_RIGHT : WHEEL_LEFT) : (value > 0 ? WHEEL_UP : WHEEL_DOWN);
    bool main_axis = code == high || !has(m->axes, high);
    if (main_axis && value && learned(button, m->id)) return true;
    if (!m->grabbed || paused) return false;
    Shortcut bindings[ACTIONS];
    char apps[8][256];
    if (!config_lookup(&config, m->id, apps, current_apps(apps), button, bindings)) {
        m->partial[horizontal] = 0;
        return false;
    }
    if (main_axis) {
        int steps = wheel_steps(&m->partial[horizontal], code == high ? value : value * 120);
        for (int i = 0; i < steps && i < 20; ++i) send_shortcut(&bindings[TAP]);
    }
    return true;
}

static void on_frame(Mouse *m)
{
    struct input_event out[MAX_FRAME + 1];
    int count = 0;
    long x = 0, y = 0;
    for (int i = 0; i < m->frame_count; ++i) {
        const struct input_event *e = &m->frame[i];
        if (e->type == EV_MSC && e->code == MSC_SCAN) m->scan = (uint32_t)e->value;
        if (e->type == EV_KEY) {
            if (on_key(m, e->code, e->value)) continue;
        } else if (e->type == EV_REL) {
            if (e->code == REL_X) x += e->value;
            else if (e->code == REL_Y) y += e->value;
            else if (e->code == REL_WHEEL || e->code == REL_HWHEEL || e->code == REL_WHEEL_HI_RES ||
                     e->code == REL_HWHEEL_HI_RES) {
                if (on_wheel(m, e->code, e->value)) continue;
            }
        } else continue;
        put(out, &count, e->type, e->code, e->value);
    }
    m->frame_count = 0;
    m->scan = 0;
    position.x += x;
    position.y += y;
    if (count && m->grabbed) {
        put(out, &count, EV_SYN, SYN_REPORT, 0);
        emit(m->output, out, count);
    }
}

static void on_mouse(Mouse *m)
{
    struct input_event data[64];
    for (;;) {
        ssize_t n = read(m->fd, data, sizeof data);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            m->dead = n == 0 || errno != EAGAIN;
            return;
        }
        int count = (int)(n / (ssize_t)sizeof *data);
        for (int i = 0; i < count; ++i) {
            if (data[i].type != EV_SYN) {
                if (m->frame_count < MAX_FRAME) m->frame[m->frame_count++] = data[i];
            } else if (data[i].code == SYN_REPORT) on_frame(m);
            else if (data[i].code == SYN_DROPPED) {
                m->frame_count = m->taken_count = 0;
                release_held(m);
                gestures_clear(&gestures, m->source);
            }
        }
        if (count < COUNT(data)) return;
    }
}

// ---- 设置与控制 ----
static void reload(bool force)
{
    struct stat info = {0};
    bool missing = stat(g_config, &info) != 0, absent;
    if (!force && missing == config_missing && info.st_size == config_stamp.st_size &&
        info.st_ino == config_stamp.st_ino && info.st_mtim.tv_sec == config_stamp.st_mtim.tv_sec &&
        info.st_mtim.tv_nsec == config_stamp.st_mtim.tv_nsec) return;
    char *text = config_read(g_config, &absent, config_error, sizeof config_error);
    if (!text && absent) {
        make_parents(g_config);
        int fd = open(g_config, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) {
            if (write(fd, default_config, sizeof default_config - 1) < 0) {}
            close(fd);
        }
        text = strdup(default_config);
        missing = stat(g_config, &info) != 0;
    }
    config_missing = missing;
    config_stamp = info;
    if (text && config_parse(text, &config, config_error, sizeof config_error)) {
        gestures_clear(&gestures, 0);
        update_devices(false);
    }
    free(text);
}

static bool read_battery(const Mouse *m, char out[16])
{
    char path[PATH_MAX], text[64];
    *out = 0;
    snprintf(path, sizeof path, "%.3800s/power_supply", m->hid);
    DIR *list = opendir(path);
    for (struct dirent *entry; list && !*out && (entry = readdir(list));) {
        if (*entry->d_name == '.') continue;
        snprintf(path, sizeof path, "%.3800s/power_supply/%.200s/capacity", m->hid, entry->d_name);
        if (slurp(path, text, sizeof text) > 0 && isdigit((unsigned char)*text)) {
            snprintf(out, 16, "%d%%", atoi(text));
            break;
        }
        snprintf(path, sizeof path, "%.3800s/power_supply/%.200s/capacity_level", m->hid, entry->d_name);
        if (slurp(path, text, sizeof text) <= 0) continue;
        chomp(text);
        if (strcmp(text, "Unknown"))
            strcpy(out, !strcmp(text, "Full") || !strcmp(text, "High") ? "充足" : !strcmp(text, "Normal") ? "正常" : "偏低");
    }
    if (list) closedir(list);
    return *out;
}

static void append_json(Text *out, const char *text)
{
    append(out, "\"");
    for (; *text; ++text) {
        if (*text == '"' || *text == '\\') append(out, "\\%c", *text);
        else if ((unsigned char)*text < 0x20) append(out, "\\u%04x", *text);
        else append(out, "%c", *text);
    }
    append(out, "\"");
}

// plain 供托盘使用：第一行为状态，第二行为说明，其后每行一只鼠标。
static void status(Text *out, bool plain)
{
    static Text devices;
    const char *problem = NULL;
    int count = 0, rules = 0;
    devices.size = 0;
    devices.data[0] = 0;
    for (int node = 0; node < MAX_MICE; ++node) {
        Mouse *m = mice[node];
        if (!is_primary(m)) continue;
        Session *s = find_session(m->id);
        char battery[16];
        bool active = m->grabbed, ready = false, power = read_battery(m, battery);
        if (s) {
            pthread_mutex_lock(&s->lock);
            if (!power) strcpy(battery, s->battery);
            active |= s->active_count > 0;
            ready = s->ready;
            if (s->wanted.count && s->problem && !problem) problem = s->problem;
            pthread_mutex_unlock(&s->lock);
        }
        if (plain) {
            for (const char *p = m->name; *p; ++p) append(&devices, "%c", (unsigned char)*p < 0x20 ? ' ' : *p);
            append(&devices, "%s%s\n", *battery ? "   电量 " : "", battery);
        } else {
            append(&devices, "%s{\"id\": \"%s\", \"name\": ", count ? ", " : "", m->id);
            append_json(&devices, m->name);
            append(&devices, ", \"battery\": \"%s\", \"active\": %s, \"special\": %s, \"special_ready\": %s}", battery,
                   active ? "true" : "false", s ? "true" : "false", ready ? "true" : "false");
        }
        ++count;
    }
    for (int i = 0; i < config.count; ++i) {
        const Rule *a = &config.rules[i];
        bool repeated = !a->shortcut.kind;
        for (int j = i + 1; j < config.count && !repeated; ++j) {
            const Rule *b = &config.rules[j];
            repeated = a->button == b->button && a->action == b->action && !strcmp(a->device, b->device) &&
                       !strcmp(a->app ? a->app : "", b->app ? b->app : "");
        }
        rules += !repeated;
    }
    if (send_error) problem = send_error;
    if (blocked) problem = blocked;
    if (*config_error) problem = config_error;
    char text[320];
    if (paused) strcpy(text, "已暂停");
    else if (problem) snprintf(text, sizeof text, "%s", problem);
    else if (!count) strcpy(text, "没有找到鼠标");
    else snprintf(text, sizeof text, "正在工作 · 已设置 %d 个操作", rules);
    if (plain) {
        append(out, "%s\n%s\n%s", paused ? "paused" : problem ? "warning" : count ? "active" : "idle", text, devices.data);
        return;
    }
    append(out, "{\"text\": ");
    append_json(out, text);
    append(out, ", \"problem\": ");
    append_json(out, problem ? problem : "");
    append(out, ", \"paused\": %s, \"devices\": [%s]}\n", paused ? "true" : "false", devices.data);
}

static void refresh_sessions(void)
{
    for (int i = 0; i < MAX_SESSIONS; ++i)
        if (sessions[i]) {
            CidSet wanted = sessions[i]->wanted;  // 只有主线程会修改 wanted。
            session_configure(sessions[i], &wanted, learner >= 0, true);
        }
}

static void on_request(int fd)
{
    static Text answer;
    char command[256];
    ssize_t n = recv(fd, command, sizeof command - 1, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (fd == learner) {  // 设置窗口已取消识别。
        end_learning("");
        return;
    }
    if (n <= 0) { reply(fd, "", 0); return; }
    command[n] = 0;
    chomp(command);
    bool plain = false;
    if (!strcmp(command, "learn")) {
        end_learning("{\"button\": null}\n");
        learner = fd;
        learn_until = seconds(CLOCK_MONOTONIC) + LEARN_TIME;
        update_devices(false);
        return;
    }
    if (!strncmp(command, "tray-", 5)) {
        plain = true;
        memmove(command, command + 5, strlen(command + 5) + 1);
    }
    if (!strcmp(command, "pause") || !strcmp(command, "resume")) {
        paused = *command == 'p';
        gestures_clear(&gestures, 0);
        update_devices(false);
    } else if (!strcmp(command, "reload")) reload(true);
    else if (!strcmp(command, "refresh")) {
        memset(ignored, 0, sizeof ignored);
        scan(true);
        refresh_sessions();
    } else if (!strcmp(command, "quit")) running = 0;
    answer.size = 0;
    status(&answer, plain);
    reply(fd, answer.data, answer.size);
}

static bool start_server(void)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (!prepare_runtime() || strlen(g_socket) >= sizeof address.sun_path) return false;
    strcpy(address.sun_path, g_socket);
    server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    unlink(g_socket);
    return server >= 0 && !bind(server, (struct sockaddr *)&address, sizeof address) && !listen(server, 8);
}

static void on_signal(int number)
{
    (void)number;
    running = 0;
}

static int run(void)
{
    prctl(PR_SET_PDEATHSIG, SIGTERM);  // 托盘进程结束时一起结束。
    struct sigaction action = {.sa_handler = on_signal};
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
    only = getenv("MOUSELOGI_TEST_DEVICE");
    gestures.send = send_shortcut;
    gestures.native = native_click;
    if (pipe2(events, O_NONBLOCK | O_CLOEXEC) || !start_server()) {
        perror("无法启动按键后台");
        return 1;
    }
    open_outputs();
    reload(true);
    double next_scan = 0, asleep = seconds(CLOCK_BOOTTIME) - seconds(CLOCK_MONOTONIC);
    while (running) {
        double now = seconds(CLOCK_MONOTONIC);
        if (now >= next_scan) {
            next_scan = now + 1;
            double offset = seconds(CLOCK_BOOTTIME) - seconds(CLOCK_MONOTONIC);
            if (offset - asleep > 2) refresh_sessions();  // 系统休眠过，重新接管罗技特殊按键。
            asleep = offset;
            scan(false);
            reload(false);
        }
        if (learner >= 0 && now >= learn_until) end_learning("{\"button\": null}\n");
        double due = gestures_tick(&gestures, now, position);
        double left = (due > 0 && due < next_scan ? due : next_scan) - seconds(CLOCK_MONOTONIC);

        struct pollfd waits[2 + MAX_CLIENTS + MAX_MICE];
        int count = 0, owners[2 + MAX_CLIENTS + MAX_MICE];
        waits[count++] = (struct pollfd){.fd = events[0], .events = POLLIN};
        waits[count++] = (struct pollfd){.fd = server, .events = POLLIN};
        for (int i = 0; i < MAX_CLIENTS; ++i)
            if (clients[i].on) { owners[count] = -1; waits[count++] = (struct pollfd){.fd = clients[i].fd, .events = POLLIN}; }
        for (int i = 0; i < MAX_MICE; ++i)
            if (mice[i]) { owners[count] = i; waits[count++] = (struct pollfd){.fd = mice[i]->fd, .events = POLLIN}; }
        if (poll(waits, (nfds_t)count, left > 0 ? (int)(left * 1000) + 1 : 0) <= 0) continue;
        // 先处理鼠标，再处理可能改变设备列表的命令。
        for (int i = 2; i < count; ++i)
            if (waits[i].revents && owners[i] >= 0) {
                Mouse *m = mice[owners[i]];
                on_mouse(m);
                if (m->dead) { drop_mouse(owners[i]); next_scan = 0; }
            }
        if (waits[0].revents) on_cids();
        for (int i = 2; i < count; ++i)
            for (int j = 0; waits[i].revents && owners[i] < 0 && j < MAX_CLIENTS; ++j)
                if (clients[j].on && clients[j].fd == waits[i].fd) { on_request(waits[i].fd); break; }
        if (waits[1].revents) {
            int fd = accept4(server, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK), slot = 0;
            while (slot < MAX_CLIENTS && clients[slot].on) ++slot;
            if (fd >= 0 && slot < MAX_CLIENTS) clients[slot] = (Client){true, fd};
            else if (fd >= 0) close(fd);
        }
    }
    for (int i = 0; i < MAX_SESSIONS; ++i) if (sessions[i]) session_stop(sessions[i]);
    for (int i = 0; i < MAX_MICE; ++i) if (mice[i]) drop_mouse(i);  // 先把鼠标还给系统。
    struct timespec limit;
    clock_gettime(CLOCK_REALTIME, &limit);
    limit.tv_sec += 2;
    for (int i = 0; i < MAX_SESSIONS; ++i) if (sessions[i]) pthread_timedjoin_np(sessions[i]->thread, NULL, &limit);
    unlink(g_socket);
    config_free(&config);
    return 0;
}

static int check(const char *path, bool dump)
{
    char error[256];
    bool missing;
    char *text = config_read(path, &missing, error, sizeof error);
    if (!text) {
        puts(missing ? "尚未创建设置文件" : error);
        return missing ? 0 : 2;
    }
    bool ok = config_parse(text, &config, error, sizeof error);
    free(text);
    if (!ok) { puts(error); return 3; }
    if (!dump) { puts("设置正确"); return 0; }
    for (int i = 0; i < config.count; ++i) {
        const Rule *r = &config.rules[i];
        char name[32];
        button_name(r->button, name);
        printf("%s|%s|%s|%d|%d|%d\n", r->device, r->app ? r->app : "", name, r->action, r->shortcut.kind, r->shortcut.count);
    }
    return 0;
}

#ifndef TESTING
int main(int argc, char **argv)
{
    const char *option = argc > 1 ? argv[1] : "";
    init_paths();
    if (!strcmp(option, "--engine")) return run();
    if (!strcmp(option, "--check")) return check(argc > 2 ? argv[2] : g_config, false);
    if (!strcmp(option, "--dump") && argc > 2) return check(argv[2], true);
    if (!strcmp(option, "--list") || !strcmp(option, "--quit")) {
        static Text answer;
        if (!ask(option[2] == 'q' ? "quit" : "status", &answer)) { puts("MouseLogi 没有运行"); return 1; }
        if (option[2] == 'l') fputs(answer.data, stdout);
        return 0;
    }
    fputs("用法：mouselogi [--list | --check | --quit | --background | --notes]\n", stderr);
    return 2;
}
#endif
