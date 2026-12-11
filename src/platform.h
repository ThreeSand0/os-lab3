#ifndef PLATFORM_H
#define PLATFORM_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

void format_now(char *buf, size_t size);
int64_t mono_ms();
void sleep_ms(int ms);
int64_t get_pid();
std::string get_self_path();

void block_sigint_before_thread();
void unblock_sigint_after_thread(std::atomic<bool> *stop_flag);
void notify_main_exited();

#endif
