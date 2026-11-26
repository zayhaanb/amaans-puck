#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Milliseconds since boot; implemented by the platform layer. */
uint32_t lv_tick_src_ms(void);
#ifdef __cplusplus
}
#endif
