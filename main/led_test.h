#pragma once
/* ⚠️ 临时硬件验收代码，验证后删除（含 .c/.h 及 app_main 中的调用） */

/* 启动 SYS(GPIO6)/ERR(GPIO7) 交替闪烁任务：500ms 换相 */
void led_test_start(void);
