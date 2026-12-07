#pragma once
#include <stdint.h>
#include <stddef.h>
typedef struct { char label[17]; uint32_t address, size; } esp_partition_t;
