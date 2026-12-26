// 罗技特殊按键与电量（HID++ 2.0）。在独立线程中读写，设备无响应时不影响鼠标移动。
#pragma once
#include "common.h"
#include <dirent.h>
#include <pthread.h>

typedef struct { uint16_t items[32]; int count; } CidSet;
typedef struct { int source; uint16_t cid; bool down; } CidEvent;

typedef struct {
    pthread_t thread;
    int source, events, wake[2];  // events 是主线程的管道，写入 CidEvent。
    char path[64], device[13];
    int (*opener)(const char *);
    pthread_mutex_t lock;  // 保护以下各项，直到分隔线。
    CidSet wanted;
    bool learning, refresh, stopping, finished, ready;
    int active_count;
    char battery[16];
    const char *problem;
    // ---- 以下只由工作线程使用 ----
    int fd;
    uint8_t index, keys, wireless;
    bool restore;
    CidSet available, active, down;
    double battery_at;
} Session;

static bool cid_has(const CidSet *set, uint16_t cid)
{
    for (int i = 0; i < set->count; ++i) if (set->items[i] == cid) return true;
    return false;
}

static void cid_add(CidSet *set, uint16_t cid)
{
    if (set->count < COUNT(set->items) && !cid_has(set, cid)) set->items[set->count++] = cid;
}

static void cid_remove(CidSet *set, uint16_t cid)
{
    for (int i = 0; i < set->count; ++i) if (set->items[i] == cid) { set->items[i--] = set->items[--set->count]; }
}

static bool hid_identity(const char *folder, char id[64], char owner[128])
{
    char path[PATH_MAX], text[2048];
    *id = *owner = 0;
    snprintf(path, sizeof path, "%.4000s/uevent", folder);
    if (slurp(path, text, sizeof text) < 0) return false;
    char phys[128] = "", *state = NULL;
    for (char *line = strtok_r(text, "\n", &state); line; line = strtok_r(NULL, "\n", &state)) {
        if (!strncmp(line, "HID_ID=", 7)) snprintf(id, 64, "%s", line + 7);
        else if (!strncmp(line, "HID_UNIQ=", 9)) snprintf(owner, 128, "%s", line + 9);
        else if (!strncmp(line, "HID_PHYS=", 9)) snprintf(phys, sizeof phys, "%s", line + 9);
    }
    if (!*owner) {
        phys[strcspn(phys, "/")] = 0;
        snprintf(owner, 128, "%s", phys);
    }
    return *id != 0;
}

// 找到与鼠标同属一个硬件、支持 HID++ 长报告的 hidraw 节点。
static bool find_hidraw(const char *hid_folder, char out[64])
{
    char id[64], owner[128], other_id[64], other_owner[128], path[PATH_MAX], folder[PATH_MAX];
    if (!hid_identity(hid_folder, id, owner) || !strcasestr(id, ":0000046D:")) return false;
    DIR *list = opendir("/sys/class/hidraw");
    if (!list) return false;
    bool found = false;
    for (struct dirent *entry; !found && (entry = readdir(list));) {
        unsigned char report[4097];
        if (strncmp(entry->d_name, "hidraw", 6)) continue;
        snprintf(path, sizeof path, "/sys/class/hidraw/%s/device", entry->d_name);
        if (!realpath(path, folder) || !hid_identity(folder, other_id, other_owner) ||
            strcmp(id, other_id) || strcmp(owner, other_owner)) continue;
        snprintf(path, sizeof path, "%.4000s/report_descriptor", folder);
        ssize_t n = slurp(path, report, sizeof report);
        if (n > 0 && memmem(report, (size_t)n, "\x85\x11", 2)) {
            snprintf(out, 64, "/dev/%.50s", entry->d_name);
            found = true;
        }
    }
    closedir(list);
    return found;
}

static void session_wake(Session *s)
{
    if (write(s->wake[1], "x", 1) < 0) {}
}

static void session_configure(Session *s, const CidSet *wanted, bool learning, bool refresh)
{
    pthread_mutex_lock(&s->lock);
    bool changed = refresh || learning != s->learning || wanted->count != s->wanted.count;
    for (int i = 0; i < wanted->count; ++i) changed |= !cid_has(&s->wanted, wanted->items[i]);
    if (changed) {
        s->wanted = *wanted;
        s->learning = learning;
        s->refresh |= refresh;
    }
    pthread_mutex_unlock(&s->lock);
    if (changed) session_wake(s);
}

static void session_stop(Session *s)
{
    pthread_mutex_lock(&s->lock);
    s->stopping = true;
    pthread_mutex_unlock(&s->lock);
    session_wake(s);
}

static bool session_stopping(Session *s)
{
    pthread_mutex_lock(&s->lock);
    bool result = s->stopping;
    pthread_mutex_unlock(&s->lock);
    return result;
}

static void session_event(Session *s, uint16_t cid, bool down)
{
    CidEvent event = {.source = s->source, .cid = cid, .down = down};
    if (write(s->events, &event, sizeof event) < 0) {}
}

static void session_notify(Session *s, const uint8_t *data, ssize_t n)
{
    if (n < 6 || data[0] != 0x11 || data[3] & 0x0F) return;
    if (s->keys && data[2] == s->keys && data[3] == 0) {
        CidSet down = {0};
        for (int i = 4; i + 1 < n && i < 12; i += 2) {
            uint16_t cid = (uint16_t)(data[i] << 8 | data[i + 1]);
            if (cid_has(&s->active, cid)) cid_add(&down, cid);
        }
        for (int i = 0; i < s->down.count; ++i)
            if (!cid_has(&down, s->down.items[i])) session_event(s, s->down.items[i], false);
        for (int i = 0; i < down.count; ++i)
            if (!cid_has(&s->down, down.items[i])) session_event(s, down.items[i], true);
        s->down = down;
    } else if (s->wireless && data[2] == s->wireless) s->restore = true;  // 鼠标刚唤醒，接管设置已丢失。
}

// 1 成功，0 设备拒绝或没有回答，-1 连接已断开。reply 只含参数部分。
static int hidpp_request(Session *s, uint8_t feature, uint8_t function, const uint8_t *params, int count,
                         uint8_t reply[16])
{
    uint8_t request[20] = {0x11, s->index, feature, (uint8_t)(function << 4 | 0x0A)}, data[64];
    if (count) memcpy(request + 4, params, (size_t)count);
    if (write(s->fd, request, sizeof request) != sizeof request) return errno == EAGAIN ? 0 : -1;
    double deadline = seconds(CLOCK_MONOTONIC) + 0.9, left;
    while ((left = deadline - seconds(CLOCK_MONOTONIC)) > 0) {
        struct pollfd wait = {.fd = s->fd, .events = POLLIN};
        if (poll(&wait, 1, (int)(left * 1000) + 1) <= 0) continue;
        ssize_t n = read(s->fd, data, sizeof data);
        if (n <= 0) { if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue; return -1; }
        if (n >= 5 && data[0] == 0x11 && data[2] == request[2] && data[3] == request[3]) {
            memset(reply, 0, 16);
            memcpy(reply, data + 4, (size_t)(n - 4 < 16 ? n - 4 : 16));
            return 1;
        }
        if (n >= 6 && (data[0] == 0x10 || data[0] == 0x11) && (data[2] == 0x8F || data[2] == 0xFF) &&
            data[3] == request[2] && data[4] == request[3]) return 0;
        session_notify(s, data, n);
    }
    return 0;
}

static int hidpp_feature(Session *s, uint16_t number, uint8_t *index)
{
    uint8_t params[2] = {(uint8_t)(number >> 8), (uint8_t)number}, reply[16];
    int result = hidpp_request(s, 0, 0, params, 2, reply);
    *index = result == 1 ? reply[0] : 0;
    return result;
}

static int hidpp_divert(Session *s, uint16_t cid, bool enabled)
{
    uint8_t params[5] = {(uint8_t)(cid >> 8), (uint8_t)cid, enabled ? 3 : 2}, reply[16];
    return hidpp_request(s, s->keys, 3, params, 5, reply);
}

static bool hidpp_connect(Session *s)
{
    static const uint8_t indexes[] = {0xFF, 1, 0, 2, 3, 4, 5, 6};
    uint8_t found = 0, reply[16];
    for (int i = 0; i < COUNT(indexes) && !found; ++i) {
        s->index = indexes[i];
        if (session_stopping(s) || hidpp_feature(s, 1, &found) < 0) return false;
    }
    if (!found || hidpp_feature(s, 0x1B04, &s->keys) < 0 || hidpp_feature(s, 0x1D4B, &s->wireless) < 0) return false;
    s->available.count = 0;
    int result = s->keys ? hidpp_request(s, s->keys, 0, NULL, 0, reply) : 0;
    for (uint8_t i = 0, count = result == 1 ? reply[0] : 0; i < count && result >= 0; ++i) {
        result = hidpp_request(s, s->keys, 1, &i, 1, reply);
        uint16_t cid = (uint16_t)(reply[0] << 8 | reply[1]);
        // 可接管、非虚拟，并避开左右键、中键和普通侧键。
        if (result == 1 && reply[4] & 0x20 && !(reply[4] & 0x80) && (cid < 0x50 || cid > 0x56))
            cid_add(&s->available, cid);
    }
    return result >= 0;
}

static bool hidpp_battery(Session *s)
{
    static const struct { uint16_t number; uint8_t function; } sources[] = {{0x1004, 1}, {0x1000, 0}};
    s->battery_at = seconds(CLOCK_MONOTONIC);
    for (int i = 0; i < 2; ++i) {
        uint8_t feature, reply[16];
        int result = hidpp_feature(s, sources[i].number, &feature);
        if (result == 1 && feature) result = hidpp_request(s, feature, sources[i].function, NULL, 0, reply);
        else feature = 0;
        if (result < 0) return false;
        if (!feature || result != 1) continue;
        char text[16] = "";
        if (reply[0] > 0 && reply[0] <= 100) snprintf(text, sizeof text, "%d%%", reply[0]);
        else if (!i && reply[1]) strcpy(text, reply[1] == 8 ? "充足" : reply[1] == 4 ? "正常" : "偏低");
        if (!*text) continue;
        pthread_mutex_lock(&s->lock);
        strcpy(s->battery, text);
        pthread_mutex_unlock(&s->lock);
        break;
    }
    return true;
}

static void release_down(Session *s)
{
    for (int i = 0; i < s->down.count; ++i) session_event(s, s->down.items[i], false);
    s->down.count = 0;
}

static bool hidpp_apply(Session *s)
{
    pthread_mutex_lock(&s->lock);
    CidSet wanted = s->wanted, target = wanted;
    bool learning = s->learning, refresh = s->refresh || s->restore;
    s->refresh = s->restore = false;
    pthread_mutex_unlock(&s->lock);
    if (refresh) {
        release_down(s);
        s->active.count = 0;
        if (!hidpp_battery(s)) return false;
    }
    for (int i = 0; learning && i < s->available.count; ++i) cid_add(&target, s->available.items[i]);
    if (s->keys) {
        CidSet current = s->active;
        for (int i = 0; i < current.count; ++i)
            if (!cid_has(&target, current.items[i])) {
                if (hidpp_divert(s, current.items[i], false) < 0) return false;
                cid_remove(&s->active, current.items[i]);
            }
        for (int i = 0; i < target.count; ++i)
            if (!cid_has(&s->active, target.items[i])) {
                int result = hidpp_divert(s, target.items[i], true);
                if (result < 0) return false;
                if (result) cid_add(&s->active, target.items[i]);
                else if (hidpp_divert(s, target.items[i], false) < 0) return false;
            }
    }
    bool missing = false;
    for (int i = 0; i < wanted.count; ++i) missing |= !cid_has(&s->active, wanted.items[i]);
    pthread_mutex_lock(&s->lock);
    s->ready = s->keys != 0;
    s->active_count = s->active.count;
    s->problem = missing ? "部分罗技特殊按键未启用" : NULL;
    pthread_mutex_unlock(&s->lock);
    return true;
}

static void drain(int fd)
{
    char buffer[256];
    while (read(fd, buffer, sizeof buffer) > 0) {}
}

static void session_serve(Session *s)
{
    if (!hidpp_connect(s) || !hidpp_apply(s)) return;
    while (!session_stopping(s)) {
        struct pollfd waits[] = {{.fd = s->fd, .events = POLLIN}, {.fd = s->wake[0], .events = POLLIN}};
        if (poll(waits, 2, 60000) < 0 && errno != EINTR) return;
        if (waits[0].revents) {
            uint8_t data[64];
            ssize_t n = read(s->fd, data, sizeof data);
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return;
            session_notify(s, data, n);
        }
        if (waits[1].revents) drain(s->wake[0]);
        if (session_stopping(s)) return;
        if (seconds(CLOCK_MONOTONIC) - s->battery_at > 1800 && !hidpp_battery(s)) return;
        if ((waits[1].revents || s->restore) && !hidpp_apply(s)) return;
    }
}

static int open_hidraw(const char *path)
{
    return open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
}

static void *session_run(void *argument)
{
    Session *s = argument;
    while (!session_stopping(s)) {
        const char *problem = "罗技特殊按键正在重连";
        s->fd = s->opener(s->path);
        if (s->fd < 0) {
            if (errno == EACCES || errno == EPERM) problem = "没有读取罗技特殊按键的权限，请安装 deb 安装包";
        } else {
            s->restore = true;
            session_serve(s);
            // 恢复鼠标原状。设备已断开时第一次写入就会失败。
            for (int i = 0; i < s->active.count && hidpp_divert(s, s->active.items[i], false) >= 0; ++i) {}
            close(s->fd);
            s->fd = -1;
        }
        release_down(s);
        s->active.count = 0;
        pthread_mutex_lock(&s->lock);
        s->ready = false;
        s->active_count = 0;
        s->problem = problem;
        bool stopping = s->stopping;
        pthread_mutex_unlock(&s->lock);
        if (stopping) break;
        struct pollfd wait = {.fd = s->wake[0], .events = POLLIN};
        poll(&wait, 1, 10000);
        drain(s->wake[0]);
    }
    pthread_mutex_lock(&s->lock);
    s->finished = true;
    pthread_mutex_unlock(&s->lock);
    return NULL;
}

static Session *session_start(int source, const char *device, const char *path, int events,
                              int (*opener)(const char *))
{
    Session *s = calloc(1, sizeof *s);
    if (!s || pipe2(s->wake, O_NONBLOCK | O_CLOEXEC)) { free(s); return NULL; }
    s->source = source;
    s->events = events;
    s->opener = opener;
    s->fd = -1;
    snprintf(s->path, sizeof s->path, "%s", path);
    snprintf(s->device, sizeof s->device, "%s", device);
    pthread_mutex_init(&s->lock, NULL);
    pthread_attr_t options;
    sigset_t all, old;
    pthread_attr_init(&options);
    pthread_attr_setstacksize(&options, 128 * 1024);
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);  // 信号只交给主线程。
    int failed = pthread_create(&s->thread, &options, session_run, s);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    pthread_attr_destroy(&options);
    if (!failed) return s;
    close(s->wake[0]);
    close(s->wake[1]);
    free(s);
    return NULL;
}

static void session_free(Session *s)
{
    pthread_join(s->thread, NULL);
    pthread_mutex_destroy(&s->lock);
    close(s->wake[0]);
    close(s->wake[1]);
    free(s);
}
