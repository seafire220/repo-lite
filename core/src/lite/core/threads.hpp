// A thread with a name and a stack of a given size. On the board, ESP-IDF's pthreads (FreeRTOS tasks underneath)
// take the stack size from a setting made just before the thread starts; on a computer it is std::thread as it is.
#pragma once

#include <cstddef>
#include <functional>
#include <thread>

namespace lite::core {

// Stacks for the conversation's threads: a reply's own (instructions, plans, memory), and those that wait on the
// network (a TLS handshake needs several kilobytes).
constexpr size_t kReplyStack = 32 * 1024;
constexpr size_t kNetStack = 16 * 1024;
constexpr size_t kSmallStack = 6 * 1024;

std::thread start_thread(const char* name, size_t stack_bytes, std::function<void()> fn);

}  // namespace lite::core
