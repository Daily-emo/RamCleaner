// Memory Cleaner, derived from Mem Reduct.
// Copyright (c) 2011-2025 Henry++

#include "silent_main.h"
#include <sddl.h>
#include <winternl.h>

#include "memory_cleaner.h"
#include "result_popup.h"

C_ASSERT (REDUCT_MASK_DEFAULT == 0xE7);

static BOOL memory_cleaner_enable_privilege (
	_In_ HANDLE token,
	_In_ PCWSTR name
	)
{
	TOKEN_PRIVILEGES privilege = {0};

	if (!LookupPrivilegeValueW (NULL, name, &privilege.Privileges[0].Luid))
		return FALSE;

	privilege.PrivilegeCount = 1;
	privilege.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

	return AdjustTokenPrivileges (token, FALSE, &privilege, 0, NULL, NULL) &&
		GetLastError () == ERROR_SUCCESS;
}

static BOOL memory_cleaner_prepare_token (VOID)
{
	TOKEN_ELEVATION elevation;
	DWORD length;
	HANDLE token;
	BOOL ready;

	if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &token))
		return FALSE;

	ready = GetTokenInformation (token, TokenElevation, &elevation, sizeof (elevation), &length) &&
		elevation.TokenIsElevated &&
		memory_cleaner_enable_privilege (token, SE_PROF_SINGLE_PROCESS_NAME) &&
		memory_cleaner_enable_privilege (token, SE_INCREASE_QUOTA_NAME);

	CloseHandle (token);
	return ready;
}

INT APIENTRY wWinMain (
	_In_ HINSTANCE instance,
	_In_opt_ HINSTANCE previous_instance,
	_In_ LPWSTR command_line,
	_In_ INT show_command
	)
{
	SECURITY_ATTRIBUTES attributes = {sizeof (attributes), NULL, FALSE};
	MEMORY_CLEANER_RESULT result;
	HANDLE mutex;
	DWORD mutex_status;

	UNREFERENCED_PARAMETER (instance);
	UNREFERENCED_PARAMETER (previous_instance);
	UNREFERENCED_PARAMETER (command_line);
	UNREFERENCED_PARAMETER (show_command);

	SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

	if (!memory_cleaner_prepare_token ())
		return MEMORY_CLEANER_EXIT_PRIVILEGE;

	// Administrators and SYSTEM can detect a running instance across accounts and sessions.
	if (!ConvertStringSecurityDescriptorToSecurityDescriptorW (
		L"D:P(A;;0x00100000;;;SY)(A;;0x00100000;;;BA)", // SYNCHRONIZE
		SDDL_REVISION_1,
		&attributes.lpSecurityDescriptor,
		NULL
		))
	{
		return MEMORY_CLEANER_EXIT_MUTEX;
	}

	// Keep the mutex alive through cleaning and dismissal of the result dialog.
	SetLastError (ERROR_SUCCESS);
	mutex = CreateMutexExW (&attributes, MEMORY_CLEANER_MUTEX_NAME, 0, SYNCHRONIZE);
	mutex_status = GetLastError ();
	LocalFree (attributes.lpSecurityDescriptor);

	if (!mutex)
		return MEMORY_CLEANER_EXIT_MUTEX;

	if (mutex_status == ERROR_ALREADY_EXISTS)
	{
		CloseHandle (mutex);
		return MEMORY_CLEANER_EXIT_BUSY;
	}

	memory_cleaner_run (REDUCT_MASK_DEFAULT, NULL, NULL, &result);

	if (result.available_change_valid)
		memory_cleaner_show_result (result.available_change_bytes);

	CloseHandle (mutex);

	if (result.failed_mask)
		return MEMORY_CLEANER_EXIT_OPERATION;

	if (!result.available_change_valid)
		return MEMORY_CLEANER_EXIT_SAMPLE;

	return MEMORY_CLEANER_EXIT_SUCCESS;
}
