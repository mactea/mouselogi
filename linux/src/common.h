// 两个后台程序共用的小工具。
#pragma once
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

typedef struct { char data[8192]; size_t size; } Text;

__attribute__((format(printf, 2, 3)))
static inline void append(Text *t, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsnprintf(t->data + t->size, sizeof t->data - t->size, format, args);
    va_end(args);
    if (n > 0) t->size += (size_t)n;
    if (t->size >= sizeof t->data) t->size = sizeof t->data - 1;
}

static inline double seconds(clockid_t id)
{
    struct timespec t;
    clock_gettime(id, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

// 读取小文件并补 0。失败返回 -1。
static inline ssize_t slurp(const char *path, void *buffer, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t used = 0;
    ssize_t n = 0;
    while (used < size - 1 && (n = read(fd, (char *)buffer + used, size - 1 - used)) > 0) used += (size_t)n;
    int error = errno;
    close(fd);
    ((char *)buffer)[used] = 0;
    errno = error;
    return n < 0 ? -1 : (ssize_t)used;
}

static inline char *chomp(char *text)
{
    size_t n = strlen(text);
    while (n && isspace((unsigned char)text[n - 1])) text[--n] = 0;
    return text;
}

static inline bool valid_utf8(const char *text, size_t size)
{
    const unsigned char *s = (const unsigned char *)text, *end = s + size;
    while (s < end) {
        if (*s < 0x80) { if (!*s++) return false; continue; }
        int more = *s >= 0xC2 && *s < 0xE0 ? 1 : *s >= 0xE0 && *s < 0xF0 ? 2 : *s >= 0xF0 && *s < 0xF5 ? 3 : 0;
        if (!more || end - s <= more) return false;
        if ((*s == 0xE0 && s[1] < 0xA0) || (*s == 0xED && s[1] > 0x9F) ||
            (*s == 0xF0 && s[1] < 0x90) || (*s == 0xF4 && s[1] > 0x8F)) return false;
        for (int i = 1; i <= more; ++i) if ((s[i] & 0xC0) != 0x80) return false;
        s += more + 1;
    }
    return true;
}

static char g_config[PATH_MAX], g_runtime[PATH_MAX], g_socket[PATH_MAX], g_here[PATH_MAX];

static inline void init_paths(void)
{
    const char *home = getenv("HOME"), *config = getenv("XDG_CONFIG_HOME"), *runtime = getenv("XDG_RUNTIME_DIR");
    if (config && *config) snprintf(g_config, sizeof g_config, "%.3000s/mouselogi/config.ini", config);
    else snprintf(g_config, sizeof g_config, "%.3000s/.config/mouselogi/config.ini", home ? home : "");
    if (runtime && *runtime) snprintf(g_runtime, sizeof g_runtime, "%.3000s/mouselogi", runtime);
    else snprintf(g_runtime, sizeof g_runtime, "/tmp/mouselogi-%d/mouselogi", (int)getuid());
    snprintf(g_socket, sizeof g_socket, "%.4000s/engine.sock", g_runtime);
    ssize_t n = readlink("/proc/self/exe", g_here, sizeof g_here - 1);
    if (n < 0) n = 0;
    g_here[n] = 0;
    char *slash = strrchr(g_here, '/');
    if (slash) *slash = 0;
}

static inline void make_parents(const char *path)
{
    char copy[PATH_MAX];
    snprintf(copy, sizeof copy, "%s", path);
    for (char *p = copy + 1; *p; ++p) if (*p == '/') { *p = 0; mkdir(copy, 0700); *p = '/'; }
}

static inline bool prepare_runtime(void)
{
    struct stat info;
    make_parents(g_runtime);
    mkdir(g_runtime, 0700);
    if (lstat(g_runtime, &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == getuid() && !(info.st_mode & 077))
        return true;
    fprintf(stderr, "运行目录权限不安全：%s\n", g_runtime);
    return false;
}

// 启动不需要等待的程序。两次 fork 后由系统回收，不留下僵尸进程。
static inline void launch(const char *program, const char *first, const char *second)
{
    pid_t child = fork();
    if (child == 0) {
        if (fork() == 0) {
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, NULL);
            setsid();
            int null = open("/dev/null", O_RDWR);
            if (null >= 0) { dup2(null, 0); dup2(null, 1); dup2(null, 2); }
            execlp(program, program, first, second, (char *)NULL);
        }
        _exit(0);
    }
    if (child > 0) while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
}

static inline void launch_app(const char *first, const char *second)
{
    char path[PATH_MAX + 16];
    snprintf(path, sizeof path, "%s/mouselogi.sh", g_here);
    launch(path, first, second);
}

// 向按键后台发一条命令。
static inline bool ask(const char *command, Text *answer)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    struct timeval wait = {.tv_sec = 1};
    answer->size = 0;
    answer->data[0] = 0;
    if (strlen(g_socket) >= sizeof address.sun_path) return false;
    strcpy(address.sun_path, g_socket);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    ssize_t n = -1;
    if (connect(fd, (struct sockaddr *)&address, sizeof address) == 0 &&
        send(fd, command, strlen(command), MSG_NOSIGNAL) > 0)
        while ((n = recv(fd, answer->data + answer->size, sizeof answer->data - 1 - answer->size, 0)) > 0)
            answer->size += (size_t)n;
    close(fd);
    answer->data[answer->size] = 0;
    return n == 0 && answer->size;
}
