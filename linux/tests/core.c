// 按键规则、手势和罗技协议测试。直接包含后台源码，不创建任何设备。
#define TESTING
#include "../src/engine.c"
#undef NDEBUG
#include <assert.h>

static char sent[256];
static void record(const Shortcut *s)
{
    char part[16];
    if (s->kind == KEYS) snprintf(part, sizeof part, "%d ", s->keys[s->count - 1]);
    else snprintf(part, sizeof part, "k%d ", s->kind);
    strcat(sent, part);
}
static void record_native(int source, int code)
{
    (void)source;
    char part[16];
    snprintf(part, sizeof part, "n%d ", code);
    strcat(sent, part);
}
#define EXPECT(text) do { if (strcmp(sent, text)) { printf("%d: [%s] != [%s]\n", __LINE__, sent, text); abort(); } *sent = 0; } while (0)

static void load(const char *text)
{
    char *copy = strdup(text), error[256];
    if (!config_parse(copy, &config, error, sizeof error)) { puts(error); abort(); }
    free(copy);
}

static bool down(int button, double at)
{
    Shortcut own[ACTIONS], pair[ACTIONS];
    bool bound = config_lookup(&config, "", NULL, 0, button, own);
    bool paired = button <= X2 && config_lookup(&config, "", NULL, 0, SIDE_PAIR, pair);
    return gesture_down(&gestures, 1, button, bound, own, paired ? &pair[TAP] : NULL, at, (Point){0, 0}, 99);
}
static bool click(int button, double at, double length, long x)
{
    bool taken = down(button, at);
    gestures_tick(&gestures, at + length, (Point){x, 0});
    gesture_up(&gestures, 1, button, at + length, (Point){x, 0});
    return taken;
}

static void test_config(void)
{
    char apps[1][256] = {"chrome"};
    Shortcut s[ACTIONS];
    load("\xEF\xBB\xBF# x\r\nXButton1=Alt+Left\r\n[mouse:111111111111]\nMButton=Ctrl+A\n[device:222222222222]\n"
         "MButton=Ctrl+B\n[app:chrome.exe]\nCID0053=Ctrl+T\nMButton=Off\n");
    assert(config_lookup(&config, "", NULL, 0, X1, s) && s[TAP].count == 2 && s[TAP].keys[0] == KEY_LEFTALT);
    assert(!config_lookup(&config, "", NULL, 0, MIDDLE, s));
    assert(config_lookup(&config, "111111111111", NULL, 0, MIDDLE, s) && s[TAP].keys[1] == KEY_A);
    assert(config_lookup(&config, "222222222222", NULL, 0, MIDDLE, s) && s[TAP].keys[1] == KEY_B);
    assert(!config_lookup(&config, "222222222222", apps, 1, MIDDLE, s));
    assert(config_lookup(&config, "", apps, 1, CID_BASE + 0x53, s) && s[TAP].keys[1] == KEY_T);
    char bad[] = "X1=Broken", error[256];
    int before = config.count;
    assert(!config_parse(bad, &config, error, sizeof error) && strstr(error, "第 1 行") && config.count == before);
}

static void test_ids(void)
{
    // 必须与旧版后台算出的 ID 相同，否则已保存的单鼠标设置会失效。
    Mouse m = {.info = {.vendor = 0x46d, .product = 0x4082}, .raw_name = "Logitech MX Master 3"};
    device_id(&m, "a4-08-81-37");
    assert(!strcmp(m.id, "DF5CEAAB91C6"));
    Mouse n = {.info = {.vendor = 0x45e, .product = 0x823}, .raw_name = "Microsoft Microsoft® Classic IntelliMouse®"};
    device_id(&n, "");
    display_name(&n);
    assert(!strcmp(n.id, "19BFA2A93E28") && !strcmp(n.name, "Microsoft Classic IntelliMouse"));
    device_id(&n, "aa:bb:cc:01:02:0f");
    assert(!strcmp(n.id, "AABBCC01020F"));
}

static void test_gestures(void)
{
    gestures.send = record;
    gestures.native = record_native;
    load("X1=A\nX1.Double=B\nX1.Right=C\nX1.Hold=D");
    click(X1, 1, .05, 0);
    EXPECT("");
    gestures_tick(&gestures, 1.4, (Point){0, 0});
    EXPECT("30 ");
    click(X1, 2, .05, 0); click(X1, 2.2, .05, 0);
    EXPECT("48 ");
    click(X1, 3, .05, 200);
    EXPECT("46 ");
    click(X1, 4, .6, 0);
    EXPECT("32 ");
    click(X1, 5, .05, 0); click(X1, 5.5, .05, 0);  // 超过双击间隔，算两次单击。
    gestures_tick(&gestures, 6, (Point){0, 0});
    EXPECT("30 30 ");
    load("X1.Hold=D");
    click(X1, 7, .05, 0);
    EXPECT("n99 ");
    assert(!click(X2, 8, .05, 0));
    load("X1=A\nX1+X2=Win+D");
    down(X1, 9); down(X2, 9.1);
    gesture_up(&gestures, 1, X2, 9.2, (Point){0, 0});
    gesture_up(&gestures, 1, X1, 9.3, (Point){0, 0});
    click(X1, 10, .05, 0); click(X2, 11, .05, 0);
    EXPECT("32 30 n99 ");
    int partial = 0;
    for (int i = 0; i < 3; ++i) assert(!wheel_steps(&partial, 30));
    assert(wheel_steps(&partial, 30) == 1 && !wheel_steps(&partial, 30) && wheel_steps(&partial, -240) == 2);
}

static int ends[2], diverted = -1;
static int fake_open(const char *path) { (void)path; return dup(ends[0]); }
static void *fake_mouse(void *unused)
{
    uint8_t in[64];
    while (recv(ends[1], in, sizeof in, 0) == 20) {
        uint8_t out[20] = {0x11, 2, in[2], in[3]};  // 接收器会把设备编号改写为真实编号。
        int number = in[4] << 8 | in[5], function = in[3] >> 4;
        if (!in[2]) out[4] = number == 1 ? 1 : number == 0x1B04 ? 8 : number == 0x1004 ? 6 : number == 0x1D4B ? 4 : 0;
        else if (in[2] == 6) out[4] = 75;
        else if (in[2] == 8 && !function) out[4] = 2;
        else if (in[2] == 8 && function == 1) { out[5] = in[4] ? 0x53 : 0xC3; out[8] = 0x31; }
        else if (in[2] == 8 && in[5] == 0xC3) __atomic_store_n(&diverted, in[6], __ATOMIC_SEQ_CST);
        send(ends[1], out, sizeof out, 0);
    }
    return unused;
}
#define WAIT(condition) do { int n = 0; while (!(condition)) { assert(++n < 300); usleep(10000); } } while (0)

static void test_hidpp(void)
{
    pthread_t thread;
    CidEvent event;
    CidSet wanted = {{0xC3}, 1}, none = {0};
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends) && !pipe2(events, O_NONBLOCK | O_CLOEXEC));
    assert(!pthread_create(&thread, NULL, fake_mouse, NULL));
    Session *s = session_start(7, "ABCDEF", "", events[1], fake_open);
    session_configure(s, &wanted, false, false);
    WAIT(__atomic_load_n(&diverted, __ATOMIC_SEQ_CST) == 3);
    usleep(50000);
    pthread_mutex_lock(&s->lock);
    assert(!strcmp(s->battery, "75%") && s->active_count == 1 && !s->problem);
    pthread_mutex_unlock(&s->lock);
    uint8_t press[20] = {0x11, 2, 8, 0, 0, 0xC3}, up[20] = {0x11, 2, 8}, awake[20] = {0x11, 2, 4, 0, 1, 1, 1};
    send(ends[1], press, 20, 0);
    WAIT(read(events[0], &event, sizeof event) == sizeof event);
    assert(event.source == 7 && event.cid == 0xC3 && event.down);
    send(ends[1], up, 20, 0);
    WAIT(read(events[0], &event, sizeof event) == sizeof event);
    assert(!event.down);
    diverted = -1;
    send(ends[1], awake, 20, 0);
    WAIT(__atomic_load_n(&diverted, __ATOMIC_SEQ_CST) == 3);
    session_configure(s, &none, false, false);
    WAIT(__atomic_load_n(&diverted, __ATOMIC_SEQ_CST) == 2);
    session_configure(s, &none, true, false);  // 识别按键时临时接管。
    WAIT(__atomic_load_n(&diverted, __ATOMIC_SEQ_CST) == 3);
    session_stop(s);
    session_free(s);
    assert(diverted == 2);
    shutdown(ends[1], SHUT_RDWR);
    pthread_join(thread, NULL);
}

int main(void)
{
    test_config();
    test_ids();
    test_gestures();
    test_hidpp();
    config_free(&config);
    puts("PASS");
}
