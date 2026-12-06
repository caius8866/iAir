#include "app_led.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "utils_fatal.h"
#include <string.h>
// #include <stdio.h>

typedef struct {
    app_led_id_t id; /* 决定 src 属于哪个枚举：APP_LED_SYS / APP_LED_ERR */
    int src;         /* 值域由 id 决定：sys 源 或 err 源 */
    bool active;
} app_led_event_t;

#define APP_LED_TASK_STACK_SIZE 3096
#define APP_LED_EVT_SIZE 8

// 静态任务控制块栈
static StaticTask_t led_task_tcb;
// 静态任务栈
static StackType_t led_task_stack[APP_LED_TASK_STACK_SIZE];
// 任务句柄
static TaskHandle_t led_task_handle;

// led队列
static QueueHandle_t led_evt_queue;
// 队列存储区：8 个事件 × sizeof(app_led_event_t) 字节
static uint8_t led_evt_storage[APP_LED_EVT_SIZE * sizeof(app_led_event_t)];
// 队列控制块
static StaticQueue_t led_evt_queue_buf;

// 灯效结构
typedef struct {
    uint16_t on_ms;
    uint16_t off_ms;
} led_pattern_t;

// 灯效表
static const led_pattern_t led_sys_patterns[APP_LED_SYS_SRC_COUNT] = {
    [APP_LED_SYS_NORMAL] = {500, 0},
    [APP_LED_SYS_CONNECTING] = {400, 400},
    [APP_LED_SYS_UNPAIRED] = {100, 100},
    [APP_LED_SYS_PAIRING] = {100, 100},
};

//
static void led_task(void *arg) {};

void app_led_init(void) {

    led_evt_queue = xQueueCreateStatic(APP_LED_EVT_SIZE, sizeof(app_led_event_t), led_evt_storage, &led_evt_queue_buf);
    if (led_evt_queue == NULL) {
        APP_FATAL("app led queue create failed.");
    }

    led_task_handle =
        xTaskCreateStatic(led_task, "app led", APP_LED_TASK_STACK_SIZE, NULL, 1, led_task_stack, &led_task_tcb);
    if (led_task_handle == NULL) {
        APP_FATAL("app led task create failed.");
    }
}