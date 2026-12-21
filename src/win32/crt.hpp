#pragma once

#include <cstdint>

extern "C" {

void* calloc_wrap(std::int32_t count, std::int32_t size);
std::int32_t fclose_wrap(void* file);
void* fopen_wrap(void* fileName, void* mode);
std::int32_t fscanf_wrap(void* file, void* format, ...);
std::int32_t free_wrap(void* pointer);
void* malloc_wrap(std::int32_t size);
std::int32_t time_wrap(void* timer);

}
