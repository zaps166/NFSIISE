#pragma once

#include <cstdint>

extern "C" {

void* CreateFileA_wrap(void* fileName, std::int32_t desiredAccess, std::int32_t shareMode, void* attributes, std::int32_t creationDisposition, std::int32_t flagsAndAttributes, void* templateFile);
void* CreateFileMappingA_wrap(void* file, void* attributes, std::int32_t protect, std::int32_t maximumSizeHigh, std::int32_t maximumSizeLow, void* name);
std::int32_t DeleteFileA_wrap(void* fileName);
std::int32_t FindClose_wrap(void* findHandle);
void* FindFirstFileA_wrap(void* pattern, void* findData);
std::int32_t FindNextFileA_wrap(void* findHandle, void* findData);
std::int32_t GetCurrentDirectoryA_wrap(std::int32_t bufferLength, void* buffer);
std::int32_t GetFileSize_wrap(void* file, void* sizeHigh);
void* MapViewOfFile_wrap(void* mapping, std::int32_t desiredAccess, std::int32_t offsetHigh, std::int32_t offsetLow, std::int32_t numberOfBytesToMap);
std::int32_t ReadFile_wrap(void* file, void* buffer, std::int32_t numberOfBytesToRead, void* numberOfBytesRead, void* overlapped);
std::int32_t SetCurrentDirectoryA_wrap(void* pathName);
std::int32_t SetEndOfFile_wrap(void* file);
std::int32_t SetFilePointer_wrap(void* file, std::int32_t distanceToMove, void* distanceToMoveHigh, std::int32_t moveMethod);
std::int32_t UnmapViewOfFile_wrap(void* baseAddress);
std::int32_t WriteFile_wrap(void* file, void* buffer, std::int32_t numberOfBytesToWrite, void* numberOfBytesWritten, void* overlapped);

}
