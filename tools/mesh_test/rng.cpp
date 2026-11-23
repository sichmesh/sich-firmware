#include <cstdio>
#include <cstddef>
extern "C" void esp_fill_random(void* buf, size_t len) { FILE* f = fopen("/dev/urandom", "rb"); size_t r = fread(buf, 1, len, f); (void)r; fclose(f); }
