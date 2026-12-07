// PC model of the two OTA slots: the running one and the other one, in RAM (tools/phonefw_test/sim.cpp)
#pragma once
#include "esp_partition.h"
#include "esp_app_desc.h"
typedef int esp_err_t;
typedef uint32_t esp_ota_handle_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_OTA_VALIDATE_FAILED 0x1503
#define OTA_WITH_SEQUENTIAL_WRITES 0xfffffffe
typedef enum { ESP_OTA_IMG_NEW = 0, ESP_OTA_IMG_PENDING_VERIFY = 1, ESP_OTA_IMG_VALID = 2, ESP_OTA_IMG_INVALID = 3, ESP_OTA_IMG_ABORTED = 4, ESP_OTA_IMG_UNDEFINED = -1 } esp_ota_img_states_t;
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*);
const esp_partition_t* esp_ota_get_running_partition();
const esp_partition_t* esp_ota_get_last_invalid_partition();
esp_err_t esp_ota_begin(const esp_partition_t*, size_t, esp_ota_handle_t*);
esp_err_t esp_ota_write(esp_ota_handle_t, const void*, size_t);
esp_err_t esp_ota_end(esp_ota_handle_t);
esp_err_t esp_ota_abort(esp_ota_handle_t);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*);
esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t*);
esp_err_t esp_ota_get_partition_description(const esp_partition_t*, esp_app_desc_t*);
esp_err_t esp_ota_mark_app_valid_cancel_rollback();
const char* esp_err_to_name(esp_err_t);
