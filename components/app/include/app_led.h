#pragma once
#include <stdbool.h>

typedef enum {
    APP_LED_SYS = 0,
    APP_LED_ERR,
    APP_LED_COUNT,
} app_led_id_t;

/* SYS 灯：默认源 NORMAL 常驻，其他源覆盖它 */
typedef enum {
    APP_LED_SYS_NORMAL = 0,
    APP_LED_SYS_CONNECTING, // WIFI连接中
    APP_LED_SYS_UNPAIRED,   // HOMEKIT 未配对
    APP_LED_SYS_PAIRING,    // HOMEKIT 配对中
    APP_LED_SYS_SRC_COUNT,
} app_led_sys_src_t;

/* ERR灯 */
typedef enum {
    app_led_err_none = 0,
    APP_LED_ERR_LOW_BATT, // 电量低于10%
    APP_LED_ERR_NO_SET,   // 断网
    APP_LED_ERR_FAULT,    // 硬故障
    APP_LED_ERR_SRC_COUNT,
} app_led_err_src_t;

void app_led_init(void);

/* SYS 灯状态上报：未配对/配对中/连接中 */
void app_led_sys_report(app_led_sys_src_t src, bool active);

/* ERR 灯告警上报：低电/断网/故障 */
void app_led_report(app_led_err_src_t src, bool active);