#pragma once
#include <stdint.h>
#include <string.h>
typedef int esp_err_t_cd;
typedef struct { uint32_t bt[16]; uint32_t depth; bool corrupted; } esp_core_dump_bt_info_t;
typedef struct { uint32_t exc_cause, exc_vaddr; } esp_core_dump_summary_extra_info_t;
typedef struct { uint32_t exc_tcb; char exc_task[16]; uint32_t exc_pc; esp_core_dump_bt_info_t exc_bt_info; uint32_t core_dump_version; uint8_t app_elf_sha256[16]; esp_core_dump_summary_extra_info_t ex_info; } esp_core_dump_summary_t;
inline int esp_core_dump_image_check() { return getenv("SIM_DUMP") ? 0 : -1; }
inline int esp_core_dump_get_summary(esp_core_dump_summary_t* s) { strcpy(s->exc_task, "loopTask"); s->exc_pc = 0x4201abcd; s->ex_info.exc_cause = 28; s->ex_info.exc_vaddr = 0x3c000010; memcpy(s->app_elf_sha256, "70e1eef7635", 12); s->exc_bt_info.depth = 5; for (int i = 0; i < 5; i++) s->exc_bt_info.bt[i] = 0x42010000 + i * 0x1234; return 0; }
inline int esp_core_dump_image_erase() { return 0; }
