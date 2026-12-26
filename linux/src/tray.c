// 托盘图标。启动并看护按键后台。直接使用 D-Bus，不加载图形库。
#include "common.h"
#include <dirent.h>
#include <sys/file.h>
#include <systemd/sd-bus.h>

enum { ROOT, INFO, DEVICES, HEAT, LINE1, SETTINGS, OPEN_NOTES, PAUSE, OPEN_CONFIG, LINE2, QUIT, ITEMS };

static sd_bus *bus;
static char service[64], labels[ITEMS][1024], icon[32] = "mouselogi-paused", summary[320] = "正在启动…";
static uint32_t revision = 1;
static bool paused, quitting;
static volatile sig_atomic_t stop_requested;
static pid_t engine;
static double engine_started;
static int silent, failures;

static int gpu_pipe = -1, temperatures[3];  // CPU、GPU、SSD，0 表示没有。
static pid_t gpu_process;

static void publish_menu(void)
{
    ++revision;
    if (bus) sd_bus_emit_signal(bus, "/MenuBar", "com.canonical.dbusmenu", "LayoutUpdated", "ui", revision, 0);
}

// dbusmenu 把单个下划线当作快捷键标记，显示下划线要写两个。
static bool set_label(int id, const char *text)
{
    char label[sizeof labels[0]];
    size_t n = 0;
    for (; *text && n < sizeof label - 3; ++text) {
        if (*text == '_') label[n++] = '_';
        label[n++] = *text;
    }
    label[n] = 0;
    if (!strcmp(labels[id], label)) return false;
    strcpy(labels[id], label);
    return true;
}

// ---- 温度：只在打开菜单时读取 ----
static void show_heat(void)
{
    static const char *const names[] = {"CPU", "GPU", "SSD"};
    char text[128] = "";
    for (int i = 0; i < 3; ++i)
        if (temperatures[i]) {
            size_t n = strlen(text);
            snprintf(text + n, sizeof text - n, "%s%s %d°C", n ? "   " : "", names[i], temperatures[i]);
        }
    if (set_label(HEAT, text)) publish_menu();
}

static void read_heat(void)
{
    static const struct { const char *name; int kind; } kinds[] = {
        {"coretemp", 0}, {"k10temp", 0}, {"zenpower", 0}, {"cpu_thermal", 0},
        {"amdgpu", 1}, {"nouveau", 1}, {"nvme", 2}, {"drivetemp", 2}};
    int next[3] = {0};
    DIR *list = opendir("/sys/class/hwmon");
    for (struct dirent *entry; list && (entry = readdir(list));) {
        char path[512], text[64];
        int kind = -1;
        if (*entry->d_name == '.') continue;
        snprintf(path, sizeof path, "/sys/class/hwmon/%.100s/name", entry->d_name);
        if (slurp(path, text, sizeof text) <= 0) continue;
        chomp(text);
        for (int i = 0; i < COUNT(kinds); ++i) if (!strcmp(kinds[i].name, text)) kind = kinds[i].kind;
        if (kind < 0) continue;
        snprintf(path, sizeof path, "/sys/class/hwmon/%.100s", entry->d_name);
        DIR *folder = opendir(path);
        for (struct dirent *file; folder && (file = readdir(folder));) {
            size_t n = strlen(file->d_name);
            if (strncmp(file->d_name, "temp", 4) || n < 7 || strcmp(file->d_name + n - 6, "_input")) continue;
            snprintf(path, sizeof path, "/sys/class/hwmon/%.100s/%.100s", entry->d_name, file->d_name);
            int value = slurp(path, text, sizeof text) > 0 ? (atoi(text) + 500) / 1000 : 0;
            if (value > next[kind] && value < 150) next[kind] = value;
        }
        if (folder) closedir(folder);
    }
    if (list) closedir(list);
    temperatures[0] = next[0];
    temperatures[2] = next[2];
    if (next[1]) temperatures[1] = next[1];
    else if (gpu_pipe < 0 && !access("/usr/bin/nvidia-smi", X_OK)) {
        // 查询较慢，放到子进程，结果到达后再更新菜单。
        int ends[2];
        if (!pipe2(ends, O_CLOEXEC | O_NONBLOCK)) {
            gpu_process = fork();
            if (gpu_process == 0) {
                sigset_t none;
                sigemptyset(&none);
                sigprocmask(SIG_SETMASK, &none, NULL);
                dup2(ends[1], 1);
                fcntl(1, F_SETFL, 0);
                execl("/usr/bin/nvidia-smi", "nvidia-smi", "--query-gpu=temperature.gpu", "--format=csv,noheader", NULL);
                _exit(1);
            }
            close(ends[1]);
            if (gpu_process > 0) gpu_pipe = ends[0];
            else close(ends[0]);
        }
    }
    show_heat();
}

static void on_gpu(void)
{
    char text[64] = "";
    ssize_t n = read(gpu_pipe, text, sizeof text - 1);
    if (n < 0 && errno == EAGAIN) return;
    if (n > 0) {
        int value = atoi(text);
        temperatures[1] = value > 0 && value < 150 ? value : 0;
        show_heat();
    }
    close(gpu_pipe);
    gpu_pipe = -1;
}

// ---- 状态 ----
static void update(const char *command)
{
    static Text answer;
    char state[16] = "", text[320] = "正在启动…", devices[1024] = "";
    if (ask(command, &answer)) {
        char *second = strchr(answer.data, '\n'), *third = second ? strchr(second + 1, '\n') : NULL;
        if (third) {
            *second = *third = 0;
            snprintf(state, sizeof state, "%s", answer.data);
            snprintf(text, sizeof text, "%s", second + 1);
            snprintf(devices, sizeof devices, "%s", chomp(third + 1));
        }
    }
    if (*state) silent = 0;
    // 后台卡住时鼠标可能不动，立即结束它，内核会恢复鼠标。
    else if (++silent >= 3 && engine > 0) kill(engine, SIGKILL);
    if (*state) paused = !strcmp(state, "paused");
    const char *next = !strcmp(state, "active") ? "mouselogi-active" :
                       !strcmp(state, "warning") ? "mouselogi-warning" : "mouselogi-paused";
    bool changed = set_label(INFO, text);
    changed |= set_label(DEVICES, devices);
    changed |= set_label(PAUSE, paused ? "恢复快捷键" : "暂停快捷键");
    if (changed) publish_menu();
    if (strcmp(icon, next) || strcmp(summary, text)) {
        snprintf(icon, sizeof icon, "%s", next);
        snprintf(summary, sizeof summary, "%s", text);
        if (bus) {
            sd_bus_emit_signal(bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewIcon", "");
            sd_bus_emit_signal(bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewToolTip", "");
        }
    }
}

static void start_engine(void)
{
    char path[PATH_MAX + 32];
    snprintf(path, sizeof path, "%s/mouselogi-engine", g_here);
    engine_started = seconds(CLOCK_MONOTONIC);
    silent = 0;
    engine = fork();
    if (engine == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execl(path, path, "--engine", (char *)NULL);
        _exit(127);
    }
}

static void watch_engine(void)
{
    int result;
    pid_t child;
    while ((child = waitpid(-1, &result, WNOHANG)) > 0) {
        if (child != engine) continue;
        engine = 0;
        if (WIFEXITED(result) && WEXITSTATUS(result) == 0) quitting = true;  // 收到 --quit。
        failures = seconds(CLOCK_MONOTONIC) - engine_started > 60 ? 0 : failures < 6 ? failures + 1 : 6;
    }
    if (engine <= 0 && !quitting && seconds(CLOCK_MONOTONIC) - engine_started >= (failures ? 1 << failures : 0))
        start_engine();
}

// ---- 菜单（com.canonical.dbusmenu） ----
static int append_properties(sd_bus_message *m, int id)
{
    int r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r < 0) return r;
    if (id == ROOT) r = sd_bus_message_append(m, "{sv}", "children-display", "s", "submenu");
    else if (id == LINE1 || id == LINE2) r = sd_bus_message_append(m, "{sv}", "type", "s", "separator");
    else r = sd_bus_message_append(m, "{sv}{sv}{sv}", "label", "s", labels[id], "enabled", "b", id > LINE1,
                                   "visible", "b", *labels[id] != 0);
    return r < 0 ? r : sd_bus_message_close_container(m);
}

static int append_item(sd_bus_message *m, int id, bool children)
{
    int r = sd_bus_message_open_container(m, 'r', "ia{sv}av");
    if (r >= 0) r = sd_bus_message_append(m, "i", id);
    if (r >= 0) r = append_properties(m, id);
    if (r >= 0) r = sd_bus_message_open_container(m, 'a', "v");
    for (int i = INFO; id == ROOT && children && i < ITEMS && r >= 0; ++i) {
        r = sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
        if (r >= 0) r = append_item(m, i, false);
        if (r >= 0) r = sd_bus_message_close_container(m);
    }
    if (r >= 0) r = sd_bus_message_close_container(m);
    return r < 0 ? r : sd_bus_message_close_container(m);
}

static int finish(sd_bus_message *reply, int r)
{
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int get_layout(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    int parent, depth;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_read(m, "ii", &parent, &depth);
    if (r < 0) return r;
    if (parent < 0 || parent >= ITEMS) return -EINVAL;
    r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_append(reply, "u", revision);
    if (r >= 0) r = append_item(reply, parent, depth != 0);
    return finish(reply, r);
}

static int get_group(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    const int *ids;
    size_t size;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_read_array(m, 'i', (const void **)&ids, &size);
    if (r < 0) return r;
    r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(ia{sv})");
    int count = (int)(size / sizeof *ids);
    for (int i = 0; i < (count ? count : ITEMS) && r >= 0; ++i) {
        int id = count ? ids[i] : i;
        if (id < 0 || id >= ITEMS) continue;
        r = sd_bus_message_open_container(reply, 'r', "ia{sv}");
        if (r >= 0) r = sd_bus_message_append(reply, "i", id);
        if (r >= 0) r = append_properties(reply, id);
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    return finish(reply, r);
}

static int get_property(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    int id;
    const char *name;
    int r = sd_bus_message_read(m, "is", &id, &name);
    if (r < 0) return r;
    if (id <= ROOT || id >= ITEMS) return -EINVAL;
    if (!strcmp(name, "label")) return sd_bus_reply_method_return(m, "v", "s", labels[id]);
    if (!strcmp(name, "enabled")) return sd_bus_reply_method_return(m, "v", "b", id > LINE1);
    if (!strcmp(name, "visible")) return sd_bus_reply_method_return(m, "v", "b", *labels[id] != 0);
    return -EINVAL;
}

static void clicked(int id, const char *event)
{
    if (strcmp(event, "clicked")) return;
    switch (id) {
    case SETTINGS: launch_app("--settings", NULL); break;
    case OPEN_NOTES: launch_app("--notes", NULL); break;
    case PAUSE: update(paused ? "tray-resume" : "tray-pause"); break;
    case OPEN_CONFIG: launch("xdg-open", g_config, NULL); break;
    case QUIT: quitting = true; break;
    }
    unsetenv("XDG_ACTIVATION_TOKEN");
}

static int on_event(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    int id;
    const char *event;
    int r = sd_bus_message_read(m, "is", &id, &event);
    if (r < 0) return r;
    clicked(id, event);
    return sd_bus_reply_method_return(m, "");
}

static int on_event_group(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    int r = sd_bus_message_enter_container(m, 'a', "(isvu)");
    while (r >= 0 && (r = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
        int id;
        const char *event;
        r = sd_bus_message_read(m, "is", &id, &event);
        if (r >= 0) r = sd_bus_message_skip(m, "vu");
        if (r >= 0) r = sd_bus_message_exit_container(m);
        if (r >= 0) clicked(id, event);
    }
    return r < 0 ? r : sd_bus_reply_method_return(m, "ai", 0);
}

static int about_to_show(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    uint32_t before = revision;
    read_heat();
    return sd_bus_reply_method_return(m, "b", before != revision);
}

static int about_to_show_group(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    uint32_t before = revision;
    read_heat();
    return before != revision ? sd_bus_reply_method_return(m, "aiai", 1, ROOT, 0)
                              : sd_bus_reply_method_return(m, "aiai", 0, 0);
}

static int activate(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    launch_app("--settings", NULL);
    return sd_bus_reply_method_return(m, "");
}

// 桌面在点击菜单前给出一次性凭证，让新窗口能直接显示到最前面。
static int activation_token(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    const char *token;
    int r = sd_bus_message_read(m, "s", &token);
    if (r < 0) return r;
    setenv("XDG_ACTIVATION_TOKEN", token, 1);
    return sd_bus_reply_method_return(m, "");
}

static int nothing(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    return sd_bus_reply_method_return(m, "");
}

static int property(sd_bus *b, const char *path, const char *interface, const char *name, sd_bus_message *reply,
                    void *data, sd_bus_error *error)
{
    (void)b; (void)path; (void)interface; (void)data; (void)error;
    char folder[PATH_MAX + 32];
    snprintf(folder, sizeof folder, "%s/mouselogi/icons", g_here);
    static const struct { const char *name, *value; } fixed[] = {
        {"Category", "Hardware"}, {"Id", "mouselogi"}, {"Title", "MouseLogi"}, {"Status", "Active"},
        {"AttentionIconName", ""}, {"OverlayIconName", ""}, {"TextDirection", "ltr"}};
    for (int i = 0; i < COUNT(fixed); ++i)
        if (!strcmp(name, fixed[i].name))
            return sd_bus_message_append(reply, "s", !strcmp(path, "/MenuBar") && !strcmp(name, "Status") ? "normal"
                                                                                                         : fixed[i].value);
    if (!strcmp(name, "IconName")) return sd_bus_message_append(reply, "s", icon);
    if (!strcmp(name, "IconThemePath"))
        return !strcmp(path, "/MenuBar") ? sd_bus_message_append(reply, "as", 0) : sd_bus_message_append(reply, "s", folder);
    if (!strcmp(name, "ToolTip")) return sd_bus_message_append(reply, "(sa(iiay)ss)", "", 0, "MouseLogi", summary);
    if (!strcmp(name, "Menu")) return sd_bus_message_append(reply, "o", "/MenuBar");
    if (!strcmp(name, "ItemIsMenu")) return sd_bus_message_append(reply, "b", 1);
    if (!strcmp(name, "WindowId")) return sd_bus_message_append(reply, "i", 0);
    if (!strcmp(name, "Version")) return sd_bus_message_append(reply, "u", 3);
    return -EINVAL;
}

#define PROPERTY(name, type) SD_BUS_PROPERTY(name, type, property, 0, 0)
#define METHOD(name, in, out, call) SD_BUS_METHOD(name, in, out, call, SD_BUS_VTABLE_UNPRIVILEGED)
static const sd_bus_vtable item_table[] = {
    SD_BUS_VTABLE_START(0),
    PROPERTY("Category", "s"), PROPERTY("Id", "s"), PROPERTY("Title", "s"), PROPERTY("Status", "s"),
    PROPERTY("WindowId", "i"), PROPERTY("IconName", "s"), PROPERTY("IconThemePath", "s"),
    PROPERTY("AttentionIconName", "s"), PROPERTY("OverlayIconName", "s"), PROPERTY("ToolTip", "(sa(iiay)ss)"),
    PROPERTY("ItemIsMenu", "b"), PROPERTY("Menu", "o"),
    METHOD("Activate", "ii", "", activate), METHOD("SecondaryActivate", "ii", "", nothing),
    METHOD("ContextMenu", "ii", "", nothing), METHOD("Scroll", "is", "", nothing),
    METHOD("ProvideXdgActivationToken", "s", "", activation_token),
    SD_BUS_SIGNAL("NewIcon", "", 0), SD_BUS_SIGNAL("NewToolTip", "", 0), SD_BUS_SIGNAL("NewStatus", "s", 0),
    SD_BUS_VTABLE_END};
static const sd_bus_vtable menu_table[] = {
    SD_BUS_VTABLE_START(0),
    PROPERTY("Version", "u"), PROPERTY("TextDirection", "s"), PROPERTY("Status", "s"), PROPERTY("IconThemePath", "as"),
    METHOD("GetLayout", "iias", "u(ia{sv}av)", get_layout), METHOD("GetGroupProperties", "aias", "a(ia{sv})", get_group),
    METHOD("GetProperty", "is", "v", get_property), METHOD("Event", "isvu", "", on_event),
    METHOD("EventGroup", "a(isvu)", "ai", on_event_group), METHOD("AboutToShow", "i", "b", about_to_show),
    METHOD("AboutToShowGroup", "ai", "aiai", about_to_show_group),
    SD_BUS_SIGNAL("LayoutUpdated", "ui", 0), SD_BUS_SIGNAL("ItemsPropertiesUpdated", "a(ia{sv})a(ias)", 0),
    SD_BUS_VTABLE_END};

static void register_icon(void)
{
    sd_bus_call_method_async(bus, NULL, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                             "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem", NULL, NULL, "s", service);
}

// 桌面外壳重启后需要重新登记图标。
static int owner_changed(sd_bus_message *m, void *data, sd_bus_error *error)
{
    (void)data; (void)error;
    const char *name, *old, *current;
    if (sd_bus_message_read(m, "sss", &name, &old, &current) >= 0 && *current) register_icon();
    return 0;
}

static void open_bus(void)
{
    snprintf(service, sizeof service, "org.kde.StatusNotifierItem-%d-1", (int)getpid());
    int r = sd_bus_open_user(&bus);
    if (r >= 0) r = sd_bus_add_object_vtable(bus, NULL, "/StatusNotifierItem", "org.kde.StatusNotifierItem", item_table, NULL);
    if (r >= 0) r = sd_bus_add_object_vtable(bus, NULL, "/MenuBar", "com.canonical.dbusmenu", menu_table, NULL);
    if (r >= 0) r = sd_bus_request_name(bus, service, 0);
    if (r >= 0) r = sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                        "NameOwnerChanged", owner_changed, NULL);
    if (r >= 0) register_icon();
    else {
        // 没有托盘时鼠标按键仍然可用。
        fprintf(stderr, "无法显示托盘图标：%s\n", strerror(-r));
        bus = sd_bus_flush_close_unref(bus);
    }
}

static void on_signal(int number)
{
    if (number != SIGCHLD) stop_requested = 1;
}

int main(int argc, char **argv)
{
    bool settings = argc < 2 || strcmp(argv[1], "--background");
    init_paths();
    if (!prepare_runtime()) return 1;
    char path[PATH_MAX + 16];
    snprintf(path, sizeof path, "%s/lock", g_runtime);
    int lock = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) {
        if (settings) launch_app("--settings", NULL);
        return 0;
    }
    struct sigaction action = {.sa_handler = on_signal};
    static const int signals[] = {SIGTERM, SIGINT, SIGCHLD};
    sigset_t block, original;
    sigemptyset(&block);
    for (int i = 0; i < 3; ++i) { sigaction(signals[i], &action, NULL); sigaddset(&block, signals[i]); }
    signal(SIGPIPE, SIG_IGN);
    sigprocmask(SIG_BLOCK, &block, &original);  // 信号只在等待时送达，不会漏掉。

    set_label(INFO, summary);
    set_label(SETTINGS, "鼠标设置…");
    set_label(OPEN_NOTES, "云写字板…");
    set_label(PAUSE, "暂停快捷键");
    set_label(OPEN_CONFIG, "打开配置文件");
    set_label(QUIT, "退出");
    start_engine();
    open_bus();
    if (settings) launch_app("--settings", NULL);

    double next = seconds(CLOCK_MONOTONIC) + 1;
    while (!quitting && !stop_requested) {
        int r = 0;
        while (bus && (r = sd_bus_process(bus, NULL)) > 0) {}
        if (bus && r < 0) {  // 会话已结束。
            bus = sd_bus_unref(bus);
            break;
        }
        watch_engine();
        double now = seconds(CLOCK_MONOTONIC);
        if (now >= next) {
            update("tray-status");
            next = seconds(CLOCK_MONOTONIC) + 2;
            continue;
        }
        if (quitting) break;
        struct pollfd waits[2] = {{.fd = -1}, {.fd = gpu_pipe, .events = POLLIN}};
        if (bus) waits[0] = (struct pollfd){.fd = sd_bus_get_fd(bus), .events = (short)sd_bus_get_events(bus)};
        struct timespec wait = {.tv_sec = (time_t)(next - now), .tv_nsec = (long)((next - now - (double)(time_t)(next - now)) * 1e9)};
        if (ppoll(waits, 2, &wait, &original) > 0 && waits[1].revents) on_gpu();
    }
    if (engine > 0) {
        kill(engine, SIGTERM);
        int waited = 0;
        while (waited < 40 && waitpid(engine, NULL, WNOHANG) == 0) { usleep(100000); ++waited; }
        if (waited == 40) kill(engine, SIGKILL);
    }
    if (gpu_process > 0 && gpu_pipe >= 0) kill(gpu_process, SIGTERM);
    if (bus) sd_bus_flush_close_unref(bus);
    return 0;
}
