// PC stand-ins for the few Arduino / ESP-IDF calls fwupd.cpp and phonefw use (tools/phonefw_test)
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
typedef std::string String;
uint32_t millis();
struct SerialT { template <class... A> void printf(const char* f, A... a) { fprintf(stderr, f, a...); } void println(const char* s) { fprintf(stderr, "%s\n", s); } };
extern SerialT Serial;
struct EspT { uint16_t getChipRevision(); };
extern EspT ESP;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
uint32_t esp_random();
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
void* heap_caps_malloc(size_t n, int caps);
