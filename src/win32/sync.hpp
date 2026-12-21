#pragma once

#include <cstdint>

extern "C" {

std::int32_t CloseHandle_wrap(void* handle);
void* CreateEventA_wrap(void* attributes, std::int32_t manualReset, std::int32_t initialState, void* name);
void* CreateThread_wrap(void* attributes, std::int32_t stackSize, void* startAddress, void* parameter, std::int32_t creationFlags, void* threadId);
std::int32_t DeleteCriticalSection_wrap(void* criticalSection);
std::int32_t DuplicateHandle_wrap(void* sourceProcess, void* sourceHandle, void* targetProcess, void* targetHandle, std::int32_t desiredAccess, std::int32_t inheritHandle, std::int32_t options);
std::int32_t EnterCriticalSection_wrap(void* criticalSection);
std::int32_t ExitProcess_wrap(std::int32_t exitCode);
void* GetCurrentProcess_wrap();
std::int32_t GetCurrentThreadId_wrap();
void* GetCurrentThread_wrap();
std::int32_t GetLastError_wrap();
void* GetModuleHandleA_wrap(void* moduleName);
std::int32_t InitializeCriticalSection_wrap(void* criticalSection);
std::int32_t LeaveCriticalSection_wrap(void* criticalSection);
std::int32_t ResumeThread_wrap(void* thread);
std::int32_t SetEvent_wrap(void* event);
std::int32_t SetThreadPriority_wrap(void* thread, std::int32_t priority);
std::int32_t TerminateThread_wrap(void* thread, std::int32_t exitCode);
std::int32_t TryEnterCriticalSection_wrap(void* criticalSection);
std::int32_t TryEnterCriticalSectionFor_wrap(void* criticalSection, std::int32_t milliseconds);
std::int32_t WaitForMultipleObjects_wrap(std::int32_t count, void* events, std::int32_t waitAll, std::int32_t milliseconds);

}
