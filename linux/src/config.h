// 配置解析。写法与 Windows 版 config.ini 相同，规则与 mouselogi/config.py 保持一致。
#pragma once
#include "common.h"
#include <linux/input.h>

enum { X1, X2, MIDDLE, WHEEL_UP, WHEEL_DOWN, WHEEL_LEFT, WHEEL_RIGHT, SIDE_PAIR };
enum { CID_BASE = 0x10000, MEDIA_BASE = 0x20000, EXTRA_BASE = 0x30000, CONFIG_LIMIT = 1024 * 1024 };
enum { TAP, HOLD, DOUBLE, LEFT, RIGHT, UP, DOWN, ACTIONS };
enum { OFF, KEYS, WHEEL, NOTES };

typedef struct { uint8_t kind, count, wheel; uint16_t keys[16]; } Shortcut;
typedef struct { char device[13], *app; int button, action; Shortcut shortcut; } Rule;
typedef struct { Rule *rules; int count; bool has_apps; } Config;

static const char *const button_names[] = {"XButton1", "XButton2", "MButton", "WheelUp", "WheelDown", "WheelLeft",
                                           "WheelRight", "XButton1+XButton2"};
static const char *const action_names[] = {"", "HOLD", "DOUBLE", "LEFT", "RIGHT", "UP", "DOWN"};
static const char default_config[] =
    "# MouseLogi\n# 保存后自动生效。平时请用设置窗口修改，不需要编辑此文件。\n"
    "XButton1 = Alt+Left\nXButton2 = Alt+Right\n";

typedef struct { const char *name; int value; } Named;
static const Named buttons[] = {
    {"X1", X1}, {"XBUTTON1", X1}, {"BACK", X1}, {"THUMBBACK", X1},
    {"X2", X2}, {"XBUTTON2", X2}, {"FORWARD", X2}, {"THUMBFORWARD", X2},
    {"MBUTTON", MIDDLE}, {"MIDDLE", MIDDLE}, {"MIDDLEBUTTON", MIDDLE},
    {"WHEELUP", WHEEL_UP}, {"WHEELDOWN", WHEEL_DOWN}, {"WHEELLEFT", WHEEL_LEFT}, {"HWHEELLEFT", WHEEL_LEFT},
    {"WHEELRIGHT", WHEEL_RIGHT}, {"HWHEELRIGHT", WHEEL_RIGHT},
    {"XBUTTON1+XBUTTON2", SIDE_PAIR}, {"XBUTTON2+XBUTTON1", SIDE_PAIR}, {"X1+X2", SIDE_PAIR}, {"X2+X1", SIDE_PAIR},
    {"LOGIBACK", CID_BASE + 0x53}, {"LOGIFORWARD", CID_BASE + 0x56}, {"LOGIGESTURE", CID_BASE + 0xC3},
    {"GESTURE", CID_BASE + 0xC3}};
static const Named modifiers[] = {
    {"CTRL", KEY_LEFTCTRL}, {"CONTROL", KEY_LEFTCTRL}, {"SHIFT", KEY_LEFTSHIFT}, {"ALT", KEY_LEFTALT},
    {"MENU", KEY_LEFTALT}, {"LEFTALT", KEY_LEFTALT}, {"LALT", KEY_LEFTALT}, {"RIGHTALT", KEY_RIGHTALT},
    {"RALT", KEY_RIGHTALT}, {"ALTGR", KEY_RIGHTALT}, {"WIN", KEY_LEFTMETA}, {"WINDOWS", KEY_LEFTMETA},
    {"CMD", KEY_LEFTMETA}, {"COMMAND", KEY_LEFTMETA}, {"SUPER", KEY_LEFTMETA}};
#define K(name) {#name, KEY_##name}
static const Named keys[] = {
    K(A), K(B), K(C), K(D), K(E), K(F), K(G), K(H), K(I), K(J), K(K), K(L), K(M), K(N), K(O), K(P), K(Q), K(R), K(S),
    K(T), K(U), K(V), K(W), K(X), K(Y), K(Z), K(0), K(1), K(2), K(3), K(4), K(5), K(6), K(7), K(8), K(9),
    K(F1), K(F2), K(F3), K(F4), K(F5), K(F6), K(F7), K(F8), K(F9), K(F10), K(F11), K(F12), K(F13), K(F14), K(F15),
    K(F16), K(F17), K(F18), K(F19), K(F20), K(F21), K(F22), K(F23), K(F24),
    K(BACKSPACE), {"BACK", KEY_BACKSPACE}, K(TAB), K(ENTER), {"RETURN", KEY_ENTER}, K(ESC), {"ESCAPE", KEY_ESC},
    K(SPACE), K(PAGEUP), {"PGUP", KEY_PAGEUP}, K(PAGEDOWN), {"PGDN", KEY_PAGEDOWN}, K(END), K(HOME), K(LEFT), K(UP),
    K(RIGHT), K(DOWN), K(INSERT), {"INS", KEY_INSERT}, K(DELETE), {"DEL", KEY_DELETE}, {"PLUS", KEY_EQUAL}, K(MINUS),
    K(COMMA), {"PERIOD", KEY_DOT}, K(SLASH), K(SEMICOLON), {"QUOTE", KEY_APOSTROPHE}, {"BACKTICK", KEY_GRAVE},
    {"LBRACKET", KEY_LEFTBRACE}, {"RBRACKET", KEY_RIGHTBRACE}, K(BACKSLASH), {"PRINTSCREEN", KEY_SYSRQ},
    {"PRINT", KEY_SYSRQ}, K(VOLUMEUP), K(VOLUMEDOWN), K(MUTE), K(PLAYPAUSE), {"NEXTTRACK", KEY_NEXTSONG},
    {"PREVTRACK", KEY_PREVIOUSSONG}};
#undef K

static int find_name(const Named *table, int count, const char *name)
{
    for (int i = 0; i < count; ++i) if (!strcmp(table[i].name, name)) return table[i].value;
    return -1;
}
#define FIND(table, name) find_name(table, COUNT(table), name)

static char *trim(char *text)
{
    while (isspace((unsigned char)*text)) ++text;
    return chomp(text);
}

// 去掉空白、- 和 _ 并转成大写。放不下说明不可能是有效名称，返回空串。
static const char *token(const char *text, size_t size, char out[40])
{
    size_t n = 0;
    for (size_t i = 0; i < size; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (isspace(c) || c == '-' || c == '_') continue;
        if (n == 39) { n = 0; break; }
        out[n++] = (char)toupper(c);
    }
    out[n] = 0;
    return out;
}

static const char *parse_shortcut(const char *text, Shortcut *out)
{
    char name[40];
    memset(out, 0, sizeof *out);
    token(text, strlen(text), name);
    if (!strcmp(name, "OFF")) return NULL;
    if (!strcmp(name, "TOGGLENOTES")) { out->kind = NOTES; return NULL; }
    int wheel = FIND(buttons, name);
    if (wheel >= WHEEL_UP && wheel <= WHEEL_RIGHT) { out->kind = WHEEL; out->wheel = (uint8_t)wheel; return NULL; }
    uint16_t plain[16];
    int count = 0;
    bool overflow = false;
    for (const char *part = text;; ++part) {
        size_t n = strcspn(part, "+");
        token(part, n, name);
        int key = FIND(modifiers, name);
        if (key >= 0) {
            bool seen = false;
            for (int i = 0; i < out->count; ++i) seen |= out->keys[i] == key;
            if (!seen) out->keys[out->count++] = (uint16_t)key;
        } else if ((key = FIND(keys, name)) >= 0) {
            if (count < 16) plain[count++] = (uint16_t)key;
            else overflow = true;
        } else return "的快捷键无法识别";
        part += n;
        if (!*part) break;
    }
    if (overflow || out->count + count > 16) return "的快捷键过长";
    memcpy(out->keys + out->count, plain, (size_t)count * sizeof *plain);
    out->count = (uint8_t)(out->count + count);
    out->kind = KEYS;
    return NULL;
}

static const char *parse_button(char *text, int *button, int *action)
{
    static const char unknown[] = "的鼠标按键无法识别";
    static const struct { const char *name; int base; } prefixes[] = {
        {"MEDIA", MEDIA_BASE}, {"BUTTON", EXTRA_BASE}, {"CID", CID_BASE}, {"HID", CID_BASE}, {"LOGI", CID_BASE},
        {"C", CID_BASE}};
    char name[40];
    *action = TAP;
    char *dot = strchr(text, '.');
    if (dot) {
        token(dot + 1, strlen(dot + 1), name);
        for (*action = HOLD; *action < ACTIONS && strcmp(action_names[*action], name); ++*action) {}
        if (*action == ACTIONS) return unknown;
        *dot = 0;
    }
    token(text, strlen(text), name);
    *button = FIND(buttons, name);
    if (*button >= WHEEL_UP && *button <= SIDE_PAIR && *action) return "的滚轮和组合键只支持单击";
    if (*button >= 0) return NULL;
    for (int i = 0; i < COUNT(prefixes); ++i) {
        size_t n = strlen(prefixes[i].name), digits = strspn(name + (strncmp(name, prefixes[i].name, n) ? 0 : n),
                                                              "0123456789ABCDEF");
        if (strncmp(name, prefixes[i].name, n)) continue;
        if (!digits || digits > 4 || name[n + digits]) return unknown;
        long value = strtol(name + n, NULL, 16);
        *button = prefixes[i].base + (int)value;
        return value ? NULL : unknown;
    }
    return unknown;
}

// 就地统一程序名：小写，去掉 .desktop 和 .exe。
static char *app_name(char *text)
{
    text = trim(text);
    for (char *p = text; *p; ++p) if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    const char *const suffixes[] = {".desktop", ".exe"};
    for (int i = 0; i < 2; ++i) {
        size_t n = strlen(text), m = strlen(suffixes[i]);
        if (n >= m && !strcmp(text + n - m, suffixes[i])) text[n - m] = 0;
    }
    return text;
}

static const char *parse_section(char *text, char device[13], char **app)
{
    char name[40];
    *device = 0;
    *app = NULL;
    text = trim(text);
    token(text, strlen(text), name);
    if (!strcmp(name, "GLOBAL") || !strcmp(name, "DEFAULT") || !strcmp(name, "ALL")) return NULL;
    if (!strncasecmp(text, "app:", 4)) {
        *app = app_name(text + 4);
        return **app && !strpbrk(*app, "\\/[]:") ? NULL : "需要程序名称，例如 firefox";
    }
    const char *const prefixes[] = {"mouse", "device", "id"};
    for (int i = 0; i < 3; ++i) {
        size_t n = strlen(prefixes[i]);
        if (!strncasecmp(text, prefixes[i], n) && text[n] && strchr(":= \t", text[n])) {
            text += n + strspn(text + n, " \t");
            if (*text == ':' || *text == '=') ++text;
            break;
        }
    }
    char digits[256];
    int count = 0;
    for (; *text; ++text) {
        if (isxdigit((unsigned char)*text) && count < 255) digits[count++] = (char)toupper((unsigned char)*text);
        else if (!strchr(": \t_-", *text)) return "的分组名称无法识别";
    }
    if (count < 6) return "的分组名称无法识别";
    int start = count > 12 ? count - 12 : 0;
    memcpy(device, digits + start, (size_t)(count - start));
    device[count - start] = 0;
    return NULL;
}

static void config_free(Config *config)
{
    for (int i = 0; i < config->count; ++i) free(config->rules[i].app);
    free(config->rules);
    memset(config, 0, sizeof *config);
}

// 会改写 text。失败时 out 保持不变，error 写入中文原因。
static bool config_parse(char *text, Config *out, char *error, size_t error_size)
{
    Config next = {0};
    char device[13] = "", app[256] = "";
    int line_number = 0;
    if (!strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;
    while (*text) {
        size_t n = strcspn(text, "\r\n");
        char *following = text + n;
        if (*following == '\r' && following[1] == '\n') ++following;
        if (*following) ++following;
        text[n] = 0;
        char *line = trim(text);
        text = following;
        ++line_number;
        if (!*line || *line == '#' || *line == ';') continue;
        const char *problem = NULL;
        n = strlen(line);
        if (*line == '[' && line[n - 1] == ']') {
            char *name = NULL;
            line[n - 1] = 0;
            problem = parse_section(line + 1, device, &name);
            if (!problem && name && strlen(name) >= sizeof app) problem = "的程序名称过长";
            if (!problem) strcpy(app, name ? name : "");
        } else {
            Rule rule = {0};
            char *equals = strchr(line, '=');
            if (!equals) problem = "的鼠标按键无法识别";
            else {
                *equals = 0;
                problem = parse_button(line, &rule.button, &rule.action);
                if (!problem) problem = parse_shortcut(equals + 1, &rule.shortcut);
            }
            if (!problem) {
                if (next.count % 16 == 0) {
                    Rule *more = realloc(next.rules, (size_t)(next.count + 16) * sizeof rule);
                    if (!more) abort();
                    next.rules = more;
                }
                strcpy(rule.device, device);
                rule.app = *app ? strdup(app) : NULL;
                next.has_apps |= *app != 0;
                next.rules[next.count++] = rule;
            }
        }
        if (problem) {
            snprintf(error, error_size, "配置第 %d 行%s", line_number, problem);
            config_free(&next);
            return false;
        }
    }
    config_free(out);
    *out = next;
    *error = 0;
    return true;
}

// 返回文件内容，由调用者释放。missing 表示文件不存在。
static char *config_read(const char *path, bool *missing, char *error, size_t error_size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat info;
    *missing = fd < 0 && errno == ENOENT;
    if (fd < 0 || fstat(fd, &info) || !S_ISREG(info.st_mode)) {
        snprintf(error, error_size, "无法读取设置文件：%s", strerror(errno));
        if (fd >= 0) close(fd);
        return NULL;
    }
    char *text = info.st_size <= CONFIG_LIMIT ? malloc((size_t)info.st_size + 1) : NULL;
    ssize_t n = text ? read(fd, text, (size_t)info.st_size) : -1;
    close(fd);
    if (n < 0 || !valid_utf8(text, (size_t)n)) {
        snprintf(error, error_size, "%s", n < 0 ? "设置文件过大或读取失败" : "设置文件不是 UTF-8 文本");
        free(text);
        return NULL;
    }
    text[n] = 0;
    return text;
}

// 先应用全局和设备规则，再应用程序规则；同类规则以后写的为准。
static bool config_lookup(const Config *config, const char *device, char apps[][256], int app_count, int button,
                          Shortcut out[ACTIONS])
{
    memset(out, 0, sizeof(Shortcut) * ACTIONS);
    for (int specific = 0; specific < 2; ++specific)
        for (int i = 0; i < config->count; ++i) {
            const Rule *rule = &config->rules[i];
            if (rule->button != button || (rule->app != NULL) != specific) continue;
            if (*rule->device && strcmp(rule->device, device)) continue;
            bool match = !specific;
            for (int j = 0; j < app_count && !match; ++j) match = !strcmp(rule->app, apps[j]);
            if (match) out[rule->action] = rule->shortcut;
        }
    for (int i = 0; i < ACTIONS; ++i) if (out[i].kind) return true;
    return false;
}

static void button_name(int button, char out[32])
{
    if (button < CID_BASE) snprintf(out, 32, "%s", button_names[button]);
    else snprintf(out, 32, "%s%04X", button >= EXTRA_BASE ? "Button" : button >= MEDIA_BASE ? "Media" : "CID",
                  (unsigned)button & 0xFFFF);
}
