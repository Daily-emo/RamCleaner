// Memory Cleaner, derived from Mem Reduct.
// Copyright (c) 2011-2025 Henry++

#pragma once

#include <windows.h>

#define MEMORY_CLEANER_MUTEX_NAME L"Global\\MemoryCleaner-{61D5A2A3-4BEC-4BB8-AC39-E9515257AB3C}"

typedef enum _MEMORY_CLEANER_EXIT_CODE
{
	MEMORY_CLEANER_EXIT_SUCCESS = 0,
	MEMORY_CLEANER_EXIT_PRIVILEGE = 1,
	MEMORY_CLEANER_EXIT_BUSY = 2,
	MEMORY_CLEANER_EXIT_MUTEX = 3,
	MEMORY_CLEANER_EXIT_OPERATION = 4,
	MEMORY_CLEANER_EXIT_SAMPLE = 5,
} MEMORY_CLEANER_EXIT_CODE;

INT APIENTRY wWinMain (
	_In_ HINSTANCE instance,
	_In_opt_ HINSTANCE previous_instance,
	_In_ LPWSTR command_line,
	_In_ INT show_command
	);
