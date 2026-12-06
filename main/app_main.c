#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include <stdio.h>
#include "led_test.h"   /* 临时：LED 验收，验证后删除 */

static const char *TAG = "iair";

static void heartbeat_task(void *arg) {
  int count = 0;
  for (;;) {
    ESP_LOGI(TAG, "count: %d", count);
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void app_main(void) {
  xTaskCreate(heartbeat_task, "test", 4096, NULL, 1, NULL);
  led_test_start();   /* 临时：LED 验收，验证后删除 */
}
