#include "platform.h"
#include "proclaunch.h"
#include "shared.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static std::atomic<bool> g_stop{false};
static const char *LOG_FILE = "lab3.log";

/* Вызывается ТОЛЬКО под shared_lock() */
static void log_line(const char *fmt, ...) {
    FILE *f = std::fopen(LOG_FILE, "a");
    if (!f) return;

    char ts[64];
    format_now(ts, sizeof(ts));
    std::fprintf(f, "[%s] [PID %lld] ", ts, (long long)get_pid());

    va_list args;
    va_start(args, fmt);
    std::vfprintf(f, fmt, args);
    va_end(args);

    std::fprintf(f, "\n");
    std::fflush(f);
    std::fclose(f);
}

static int run_copy1() {
    shared_lock();
    log_line("start (copy 1)");
    SharedData *d = shared_data();
    d->counter += 10;
    log_line("exit (copy 1), counter = %lld", (long long)d->counter);
    shared_unlock();
    return 0;
}

static int run_copy2() {
    shared_lock();
    log_line("start (copy 2)");
    SharedData *d = shared_data();
    d->counter *= 2;
    log_line("copy 2 multiplied by 2, counter = %lld", (long long)d->counter);
    shared_unlock();

    sleep_ms(2000);

    shared_lock();
    d->counter /= 2;
    log_line("exit (copy 2), counter = %lld", (long long)d->counter);
    shared_unlock();
    return 0;
}

static void timer_thread(std::string self_path) {
    int64_t my_pid = get_pid();
    int64_t next_300ms = mono_ms() + 300;
    int64_t next_1s    = mono_ms() + 1000;
    int64_t next_3s    = mono_ms() + 3000;

    pl_process child[2] = {{0, -1}, {0, -1}};
    bool running[2] = {false, false};

    while (!g_stop) {
        int64_t now = mono_ms();
        int64_t next_event = next_300ms;
        if (next_1s < next_event) next_event = next_1s;
        if (next_3s < next_event) next_event = next_3s;

        int64_t left = next_event - now;
        if (left > 0) {
            sleep_ms((int)(left > 50 ? 50 : left));
            continue;
        }

        now = mono_ms();

        /* Тик 300 мс: инкремент + выборы ведущего + уборка зомби */
        if (now >= next_300ms) {
            next_300ms += 300;
            if (next_300ms < now) next_300ms = now + 300;

            shared_lock();
            SharedData *d = shared_data();
            d->counter += 1;

            if (d->leader_pid == my_pid) {
                d->leader_beat = now;
            } else if (d->leader_pid == 0 || (now - d->leader_beat) > 1000) {
                d->leader_pid = my_pid;
                d->leader_beat = now;
                log_line("became the leader");
            }
            shared_unlock();

            for (int i = 0; i < 2; ++i) {
                int code = 0;
                if (running[i] && pl_poll(&child[i], &code) != 0) {
                    running[i] = false;
                }
            }
        }

        /* Период 1 с: запись счётчика в лог ведущим */
        if (now >= next_1s) {
            next_1s += 1000;
            if (next_1s < now) next_1s = now + 1000;

            shared_lock();
            SharedData *d = shared_data();
            if (d->leader_pid == my_pid) {
                log_line("counter = %lld", (long long)d->counter);
            }
            shared_unlock();
        }

        /* Период 3 с: запуск двух копий ведущим */
        if (now >= next_3s) {
            next_3s += 3000;
            if (next_3s < now) next_3s = now + 3000;

            shared_lock();
            bool leader = (shared_data()->leader_pid == my_pid);
            shared_unlock();

            if (leader) {
                for (int i = 0; i < 2; ++i) {
                    int code = 0;
                    if (running[i] && pl_poll(&child[i], &code) == 0) {
                        shared_lock();
                        log_line("copy %d (pid %ld) is still running, not started",
                                 i + 1, child[i].pid);
                        shared_unlock();
                        continue;
                    }
                    const char *args[] = {self_path.c_str(), i == 0 ? "--copy1" : "--copy2", nullptr};
                    running[i] = (pl_start(args, &child[i]) == 0);
                }
            }
        }
    }

    /* Уборка при остановке потока */
    shared_lock();
    SharedData *d = shared_data();
    if (d && d->leader_pid == my_pid) {
        d->leader_pid = 0;
        d->leader_beat = 0;
    }
    shared_unlock();

    for (int i = 0; i < 2; ++i) {
        if (running[i]) {
            int dummy = 0;
            pl_wait(&child[i], &dummy);
            running[i] = false;
        }
    }
}

int main(int argc, char *argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    if (!shared_open("lab3")) {
        std::fprintf(stderr, "Failed to open shared memory\n");
        return 1;
    }

    if (argc >= 2 && std::strcmp(argv[1], "--copy1") == 0) {
        int res = run_copy1();
        shared_close();
        return res;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--copy2") == 0) {
        int res = run_copy2();
        shared_close();
        return res;
    }

    std::string self_path = get_self_path();
    if (self_path.empty()) self_path = argv[0];

    shared_lock();
    log_line("start");
    shared_unlock();

    block_sigint_before_thread();
    std::thread timer(timer_thread, self_path);
    unblock_sigint_after_thread(&g_stop);

    std::printf("Started PID = %lld. Log: %s\n", (long long)get_pid(), LOG_FILE);
    std::printf("Enter new counter value (or 'q' / Ctrl+C to exit):\n");

    char line[128];
    while (!g_stop && std::fgets(line, sizeof(line), stdin) != nullptr) {
        if (line[0] == 'q' || line[0] == 'Q') {
            g_stop = true;
            break;
        }
        char *endptr = nullptr;
        long long val = std::strtoll(line, &endptr, 10);
        if (endptr != line) {
            shared_lock();
            shared_data()->counter = (int64_t)val;
            log_line("user set counter = %lld", val);
            shared_unlock();
            std::printf("Counter set to %lld\n", val);
        }
    }

    g_stop = true;
    if (timer.joinable()) timer.join();

    shared_lock();
    log_line("exit");
    shared_unlock();

    shared_close();
    notify_main_exited();
    return 0;
}
