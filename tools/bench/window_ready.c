/*
 * 1 号（第 4 次作业）：启动至窗口可见的外部计时器，P1 与 Navit 使用同一测量方法。
 *
 * 用法：window_ready <settle_ms> <timeout_ms> -- <program> [args...]
 *   fork/exec 程序 → 每 2 ms 枚举 X 服务器（Xwayland 亦可）上 _NET_WM_PID 等于子进程 PID、
 *   map_state 为 IsViewable 且宽高 ≥ 200 的顶层窗口；首次出现即记“窗口可见”时间；
 *   再等待 settle_ms 后读取 /proc/<pid>/status 的 VmRSS/VmHWM，然后 SIGTERM（2 s 后 SIGKILL）。
 * 输出一行 JSON：{"windowMs":…, "rssKiB":…, "peakRssKiB":…, "exit":…}；超时 windowMs = -1。
 * 计时使用 CLOCK_MONOTONIC，起点为 fork 之前。只依赖 libX11：gcc -O2 window_ready.c -lX11。
 */
#define _GNU_SOURCE
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static int ignore_errors(Display* d, XErrorEvent* e) { (void)d; (void)e; return 0; }

static long window_pid(Display* d, Window w, Atom pidAtom) {
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char* data = NULL;
    long pid = -1;
    if (XGetWindowProperty(d, w, pidAtom, 0, 1, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data) {
        if (n == 1 && format == 32) pid = (long)*(unsigned long*)data;
        XFree(data);
    }
    return pid;
}

/* 深度优先：窗口管理器（Xwayland 下由合成器）可能把客户端窗口挂在框架窗口之下。 */
static int find_viewable(Display* d, Window w, Atom pidAtom, long pid, int depth) {
    if (window_pid(d, w, pidAtom) == pid) {
        XWindowAttributes a;
        if (XGetWindowAttributes(d, w, &a) && a.map_state == IsViewable && a.width >= 200 && a.height >= 200) return 1;
    }
    if (depth > 3) return 0;
    Window root, parent, *children = NULL;
    unsigned int count = 0;
    if (!XQueryTree(d, w, &root, &parent, &children, &count)) return 0;
    int found = 0;
    for (unsigned int i = 0; i < count && !found; ++i) found = find_viewable(d, children[i], pidAtom, pid, depth + 1);
    if (children) XFree(children);
    return found;
}

static void read_rss(pid_t pid, long* rss, long* hwm) {
    char path[64], line[256];
    *rss = *hwm = -1;
    snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
    FILE* f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "VmRSS:", 6)) *rss = atol(line + 6);
        if (!strncmp(line, "VmHWM:", 6)) *hwm = atol(line + 6);
    }
    fclose(f);
}

int main(int argc, char** argv) {
    if (argc < 5 || strcmp(argv[3], "--") != 0) {
        fprintf(stderr, "usage: %s <settle_ms> <timeout_ms> -- <program> [args...]\n", argv[0]);
        return 2;
    }
    const int settle = atoi(argv[1]), timeout = atoi(argv[2]);
    Display* d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "cannot open X display\n"); return 2; }
    XSetErrorHandler(ignore_errors);
    const Atom pidAtom = XInternAtom(d, "_NET_WM_PID", False);
    const double t0 = now_ms();
    const pid_t child = fork();
    if (child == 0) {
        execvp(argv[4], argv + 4);
        _exit(127);
    }
    double ready = -1;
    int status = 0;
    while (now_ms() - t0 < timeout) {
        if (waitpid(child, &status, WNOHANG) == child) { printf("{\"windowMs\":-1,\"exit\":\"died\"}\n"); return 1; }
        if (find_viewable(d, DefaultRootWindow(d), pidAtom, child, 0)) { ready = now_ms() - t0; break; }
        usleep(2000);
    }
    long rss = -1, hwm = -1;
    if (ready >= 0) {
        usleep((useconds_t)settle * 1000);
        read_rss(child, &rss, &hwm);
    }
    kill(child, SIGTERM);
    const double stopStart = now_ms();
    int exited = 0;
    while (now_ms() - stopStart < 2000) {
        if (waitpid(child, &status, WNOHANG) == child) { exited = 1; break; }
        usleep(5000);
    }
    if (!exited) { kill(child, SIGKILL); waitpid(child, &status, 0); }
    printf("{\"windowMs\":%.3f,\"rssKiB\":%ld,\"peakRssKiB\":%ld,\"exit\":\"%s\"}\n", ready, rss, hwm,
           exited ? "term" : "killed");
    XCloseDisplay(d);
    return ready >= 0 ? 0 : 1;
}
