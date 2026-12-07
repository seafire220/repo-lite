#include "lite/core/threads.hpp"

#if defined(ESP_PLATFORM)
#include "esp_pthread.h"
#endif

namespace lite::core {

std::thread start_thread(const char* name, size_t stack_bytes, std::function<void()> fn) {
#if defined(ESP_PLATFORM)
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = stack_bytes;
    cfg.thread_name = name;
    cfg.inherit_cfg = false;
    esp_pthread_set_cfg(&cfg);
    std::thread t(std::move(fn));
    esp_pthread_cfg_t usual = esp_pthread_get_default_config();
    esp_pthread_set_cfg(&usual);
    return t;
#else
    (void)name;
    (void)stack_bytes;
    return std::thread(std::move(fn));
#endif
}

}  // namespace lite::core
