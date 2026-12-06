#pragma once

#include "esp_log.h"
#include <stdlib.h>

#define APP_FATAL(fmt, ...)                                                                                            \
    do {                                                                                                               \
        ESP_LOGE("fatal", fmt " [%s:%d]", ##__VA_ARGS__, __FILE__, __LINE__);                                          \
        abort();                                                                                                       \
    } while (0)
