#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include <cstdio>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static std::atomic<bool> *g_stop_flag = nullptr;
static std::atomic<bool> g_cleanup_done{false};

static BOOL WINAPI ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_stop_flag) *g_stop_flag = true;
        CloseHandle(GetStdHandle(STD_INPUT_HANDLE));
        for (int i = 0; i < 30 && !g_cleanup_done.load(); ++i) {
            Sleep(100);
        }
        return TRUE;
    }
    return FALSE;
}

void block_sigint_before_thread() {}

void unblock_sigint_after_thread(std::atomic<bool> *stop_flag) {
    g_stop_flag = stop_flag;
    SetConsoleCtrlHandler(ctrl_handler, TRUE);
}

void notify_main_exited() {
    g_cleanup_done = true;
}

void format_now(char *buf, size_t size) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(buf, size, "%04u-%02u-%02u %02u:%02u:%02u.%03u",
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

int64_t mono_ms() {
    return (int64_t)GetTickCount64();
}

void sleep_ms(int ms) {
    if (ms > 0) Sleep((DWORD)ms);
}

int64_t get_pid() {
    return (int64_t)GetCurrentProcessId();
}

std::string get_self_path() {
    char buf[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, buf, MAX_PATH);
    return (len > 0 && len < MAX_PATH) ? std::string(buf, len) : std::string();
}

#else

#include <csignal>
#include <ctime>
#include <limits.h>
#include <pthread.h>
#include <unistd.h>

static std::atomic<bool> *g_stop_flag = nullptr;
static sigset_t g_old_mask;

static void on_sigint(int) {
    if (g_stop_flag) *g_stop_flag = true;
}

void block_sigint_before_thread() {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, &g_old_mask);
}

void unblock_sigint_after_thread(std::atomic<bool> *stop_flag) {
    g_stop_flag = stop_flag;
    pthread_sigmask(SIG_SETMASK, &g_old_mask, nullptr);

    struct sigaction sa{};
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}

void notify_main_exited() {}

void format_now(char *buf, size_t size) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char date[32];
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(buf, size, "%s.%03ld", date, ts.tv_nsec / 1000000L);
}

int64_t mono_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000L;
}

void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
}

int64_t get_pid() {
    return (int64_t)getpid();
}

std::string get_self_path() {
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0) return std::string();
    buf[len] = '\0';
    return std::string(buf);
}

#endif
