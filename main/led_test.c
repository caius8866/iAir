/* ⚠️ 临时硬件验收代码，验证后删除 */
#include "led_test.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* 灌电流接法：阳极经 1k 到 3V3，阴极接 GPIO → 低电平点亮 */
#define LED_SYS_GPIO 6
#define LED_ERR_GPIO 7

static void led_test_task(void *arg)
{
    for (;;) {
        /* SYS 亮 / ERR 灭 */
        gpio_set_level(LED_SYS_GPIO, 0);
        gpio_set_level(LED_ERR_GPIO, 1);
        vTaskDelay(pdMS_TO_TICKS(500));

        /* 换相：SYS 灭 / ERR 亮 */
        gpio_set_level(LED_SYS_GPIO, 1);
        gpio_set_level(LED_ERR_GPIO, 0);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void led_test_start(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << LED_SYS_GPIO) | (1ULL << LED_ERR_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));

    /* 上电默认全灭（高电平） */
    gpio_set_level(LED_SYS_GPIO, 1);
    gpio_set_level(LED_ERR_GPIO, 1);

    xTaskCreate(led_test_task, "led_test", 2048, NULL, 5, NULL);
}
