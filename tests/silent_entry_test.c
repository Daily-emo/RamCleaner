#include <windows.h>
#include <sddl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#include "memory_cleaner.h"
#include "result_popup.h"
#include "silent_main.h"

#define TEST_TOKEN ((HANDLE)(ULONG_PTR)1)
#define TEST_MUTEX ((HANDLE)(ULONG_PTR)2)

typedef struct _TEST_STATE
{
	DWORD open_error;
	DWORD elevation_error;
	BOOL elevated;
	ULONG lookup_failure;
	ULONG adjust_failure;
	ULONG adjust_unassigned;
	BOOL descriptor_failure;
	DWORD mutex_error;
	ULONG failed_mask;
	LONGLONG available_change;
	BOOL valid_sample;
	BOOL use_real_mutex;
	BOOL use_production_acl;
	BOOL launch_contender;
	ULONG lookup_count;
	ULONG adjust_count;
	ULONG descriptor_count;
	ULONG create_count;
	ULONG engine_count;
	ULONG popup_count;
	ULONG token_closes;
	ULONG mutex_closes;
	ULONG descriptor_frees;
} TEST_STATE;

static TEST_STATE test;
static SECURITY_DESCRIPTOR descriptor;

static void reset_test(void)
{
	ZeroMemory(&test, sizeof(test));
	test.elevated = TRUE;
	test.valid_sample = TRUE;
	test.available_change = -123456789;
}

static void expect(DWORD actual, DWORD expected)
{
	if (actual != expected)
	{
		fprintf(stderr, "Expected %lu, got %lu\n", expected, actual);
		abort();
	}
}

static BOOL WINAPI test_open_token(HANDLE process, DWORD access, PHANDLE token)
{
	assert(process == GetCurrentProcess());
	assert(access == (TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES));
	if (test.open_error)
	{
		SetLastError(test.open_error);
		return FALSE;
	}
	*token = TEST_TOKEN;
	return TRUE;
}

static BOOL WINAPI test_token_information(HANDLE token, TOKEN_INFORMATION_CLASS kind, LPVOID buffer,
	DWORD size, PDWORD written)
{
	assert(token == TEST_TOKEN && kind == TokenElevation && size == sizeof(TOKEN_ELEVATION));
	if (test.elevation_error)
	{
		SetLastError(test.elevation_error);
		return FALSE;
	}
	((TOKEN_ELEVATION*)buffer)->TokenIsElevated = test.elevated;
	*written = sizeof(TOKEN_ELEVATION);
	return TRUE;
}

static BOOL WINAPI test_lookup(LPCWSTR system, LPCWSTR name, PLUID luid)
{
	static const WCHAR* const names[] = {SE_PROF_SINGLE_PROCESS_NAME, SE_INCREASE_QUOTA_NAME};
	assert(test.lookup_count < ARRAYSIZE(names) && system == NULL);
	assert(wcscmp(name, names[test.lookup_count]) == 0);
	if (++test.lookup_count == test.lookup_failure)
	{
		SetLastError(ERROR_NO_SUCH_PRIVILEGE);
		return FALSE;
	}
	luid->LowPart = test.lookup_count;
	luid->HighPart = 0;
	return TRUE;
}

static BOOL WINAPI test_adjust(HANDLE token, BOOL disable, PTOKEN_PRIVILEGES privileges,
	DWORD size, PTOKEN_PRIVILEGES previous, PDWORD written)
{
	assert(token == TEST_TOKEN && !disable && !size && previous == NULL && written == NULL);
	assert(privileges->PrivilegeCount == 1 && privileges->Privileges[0].Attributes == SE_PRIVILEGE_ENABLED);
	assert(privileges->Privileges[0].Luid.LowPart == ++test.adjust_count);
	if (test.adjust_count == test.adjust_failure)
	{
		SetLastError(ERROR_ACCESS_DENIED);
		return FALSE;
	}
	SetLastError(test.adjust_count == test.adjust_unassigned ? ERROR_NOT_ALL_ASSIGNED : ERROR_SUCCESS);
	return TRUE;
}

static BOOL WINAPI test_make_descriptor(LPCWSTR sddl, DWORD revision, PSECURITY_DESCRIPTOR* output,
	PULONG size)
{
	assert(sddl != NULL && revision == SDDL_REVISION_1 && size == NULL);
	++test.descriptor_count;
	if (test.use_real_mutex)
	{
		// A medium-integrity harness uses an isolated mutex ACL that permits its own process token.
		return ConvertStringSecurityDescriptorToSecurityDescriptorW(
			test.use_production_acl ? sddl : L"D:P(A;;0x00100000;;;IU)", revision, output, size);
	}
	if (test.descriptor_failure)
	{
		SetLastError(ERROR_INVALID_ACL);
		return FALSE;
	}
	*output = &descriptor;
	return TRUE;
}

static HANDLE WINAPI test_create_mutex(LPSECURITY_ATTRIBUTES security, LPCWSTR name, DWORD flags,
	DWORD access)
{
	assert(security != NULL && security->nLength == sizeof(*security) && !security->bInheritHandle);
	assert(wcscmp(name, MEMORY_CLEANER_MUTEX_NAME) == 0 && wcsncmp(name, L"Global\\", 7) == 0);
	assert(flags == 0 && access == SYNCHRONIZE && GetLastError() == ERROR_SUCCESS);
	++test.create_count;
	if (test.use_real_mutex)
		return CreateMutexExW(security, MEMORY_CLEANER_MUTEX_NAME L"-Test", flags, access);
	assert(security->lpSecurityDescriptor == &descriptor);
	SetLastError(test.mutex_error);
	if (test.mutex_error != ERROR_SUCCESS && test.mutex_error != ERROR_ALREADY_EXISTS)
		return NULL;
	return TEST_MUTEX;
}

static HLOCAL WINAPI test_free_descriptor(HLOCAL value)
{
	++test.descriptor_frees;
	if (test.use_real_mutex)
		return LocalFree(value);
	assert(value == &descriptor);
	SetLastError(ERROR_OUTOFMEMORY);
	return NULL;
}

static BOOL WINAPI test_close_handle(HANDLE handle)
{
	if (handle == TEST_TOKEN)
	{
		++test.token_closes;
		return TRUE;
	}
	++test.mutex_closes;
	if (test.use_real_mutex)
		return CloseHandle(handle);
	assert(handle == TEST_MUTEX);
	return TRUE;
}

static void run_contender(void)
{
	WCHAR path[MAX_PATH];
	WCHAR command[MAX_PATH + 32];
	STARTUPINFOW startup = {sizeof(startup)};
	PROCESS_INFORMATION process = {0};
	DWORD exit_code;
	DWORD length;

	length = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));
	assert(length && length < ARRAYSIZE(path));
	assert(swprintf_s(command, ARRAYSIZE(command), L"\"%ls\" --contender", path) > 0);
	assert(CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process));
	assert(WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0);
	assert(GetExitCodeProcess(process.hProcess, &exit_code));
	assert(CloseHandle(process.hThread));
	assert(CloseHandle(process.hProcess));
	expect(exit_code, MEMORY_CLEANER_EXIT_BUSY);
}

VOID memory_cleaner_run(ULONG mask, MEMORY_CLEANER_PROGRESS_CALLBACK progress, PVOID context,
	MEMORY_CLEANER_RESULT* result)
{
	assert(mask == 0xE7 && progress == NULL && context == NULL);
	assert(test.adjust_count == 2 && test.token_closes == 1 && test.mutex_closes == 0);
	assert(test.create_count == 1 && test.descriptor_frees == 1 && test.engine_count++ == 0);
	ZeroMemory(result, sizeof(*result));
	result->failed_mask = test.failed_mask;
	result->available_change_valid = test.valid_sample;
	result->available_change_bytes = test.available_change;
	if (test.launch_contender)
		run_contender();
}

VOID memory_cleaner_show_result(LONGLONG available_change_bytes)
{
	assert(test.valid_sample && available_change_bytes == test.available_change);
	assert(test.engine_count == 1 && test.mutex_closes == 0 && test.popup_count == 0);
	++test.popup_count;
}

#define OpenProcessToken test_open_token
#define GetTokenInformation test_token_information
#define LookupPrivilegeValueW test_lookup
#define AdjustTokenPrivileges test_adjust
#define ConvertStringSecurityDescriptorToSecurityDescriptorW test_make_descriptor
#define CreateMutexExW test_create_mutex
#define LocalFree test_free_descriptor
#define CloseHandle test_close_handle
#include "silent_main.c"

static DWORD run_entry(void)
{
	WCHAR command[] = L"";
	return (DWORD)wWinMain(NULL, NULL, command, 0);
}

static void use_real_mutex(void)
{
	BYTE sid[SECURITY_MAX_SID_SIZE];
	DWORD size = sizeof(sid);
	BOOL administrator;

	assert(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, sid, &size));
	assert(CheckTokenMembership(NULL, sid, &administrator));
	test.use_real_mutex = TRUE;
	test.use_production_acl = administrator;
}

static void check_privilege_failure(ULONG lookups, ULONG adjustments, ULONG closes)
{
	expect(run_entry(), MEMORY_CLEANER_EXIT_PRIVILEGE);
	assert(test.lookup_count == lookups && test.adjust_count == adjustments && test.token_closes == closes);
	assert(test.descriptor_count == 0 && test.create_count == 0 && test.engine_count == 0 && test.popup_count == 0);
}

int wmain(int argc, WCHAR** argv)
{
	C_ASSERT(MEMORY_CLEANER_EXIT_SUCCESS == 0);
	C_ASSERT(MEMORY_CLEANER_EXIT_PRIVILEGE == 1);
	C_ASSERT(MEMORY_CLEANER_EXIT_BUSY == 2);
	C_ASSERT(MEMORY_CLEANER_EXIT_MUTEX == 3);
	C_ASSERT(MEMORY_CLEANER_EXIT_OPERATION == 4);
	C_ASSERT(MEMORY_CLEANER_EXIT_SAMPLE == 5);

	reset_test();
	if (argc == 2 && wcscmp(argv[1], L"--contender") == 0)
	{
		DWORD result;
		use_real_mutex();
		result = run_entry();
		assert(!test.engine_count && !test.popup_count && test.mutex_closes == 1);
		return (int)result;
	}

	test.open_error = ERROR_ACCESS_DENIED;
	check_privilege_failure(0, 0, 0);
	reset_test();
	test.elevation_error = ERROR_ACCESS_DENIED;
	check_privilege_failure(0, 0, 1);
	reset_test();
	test.elevated = FALSE;
	check_privilege_failure(0, 0, 1);
	reset_test();
	test.lookup_failure = 1;
	check_privilege_failure(1, 0, 1);
	reset_test();
	test.adjust_failure = 1;
	check_privilege_failure(1, 1, 1);
	reset_test();
	test.adjust_unassigned = 2;
	check_privilege_failure(2, 2, 1);
	puts("PASS: token open, elevation query, non-elevated token, privilege lookup, adjustment and ERROR_NOT_ALL_ASSIGNED");

	reset_test();
	test.descriptor_failure = TRUE;
	expect(run_entry(), MEMORY_CLEANER_EXIT_MUTEX);
	assert(test.create_count == 0 && test.descriptor_frees == 0 && test.engine_count == 0 && test.popup_count == 0);
	reset_test();
	test.mutex_error = ERROR_ACCESS_DENIED;
	expect(run_entry(), MEMORY_CLEANER_EXIT_MUTEX);
	assert(test.descriptor_frees == 1 && test.mutex_closes == 0 && test.engine_count == 0 && test.popup_count == 0);
	reset_test();
	test.mutex_error = ERROR_ALREADY_EXISTS;
	expect(run_entry(), MEMORY_CLEANER_EXIT_BUSY);
	assert(test.descriptor_frees == 1 && test.mutex_closes == 1 && test.engine_count == 0 && test.popup_count == 0);
	puts("PASS: mutex setup and access failures, existing handle, cleanup and preserved last error");

	reset_test();
	expect(run_entry(), MEMORY_CLEANER_EXIT_SUCCESS);
	assert(test.engine_count == 1 && test.popup_count == 1 && test.mutex_closes == 1);
	reset_test();
	test.valid_sample = FALSE;
	expect(run_entry(), MEMORY_CLEANER_EXIT_SAMPLE);
	assert(test.engine_count == 1 && test.popup_count == 0 && test.mutex_closes == 1);
	reset_test();
	test.failed_mask = REDUCT_SYSTEM_FILE_CACHE;
	test.available_change = 456789123;
	expect(run_entry(), MEMORY_CLEANER_EXIT_OPERATION);
	assert(test.engine_count == 1 && test.popup_count == 1 && test.mutex_closes == 1);
	reset_test();
	test.valid_sample = FALSE;
	test.failed_mask = REDUCT_SYSTEM_FILE_CACHE;
	expect(run_entry(), MEMORY_CLEANER_EXIT_OPERATION);
	assert(test.engine_count == 1 && test.popup_count == 0 && test.mutex_closes == 1);
	puts("PASS: single default engine call, signed result popup, sample failure and operation failure precedence");

	reset_test();
	use_real_mutex();
	test.launch_contender = TRUE;
	expect(run_entry(), MEMORY_CLEANER_EXIT_SUCCESS);
	assert(test.popup_count == 1 && test.mutex_closes == 1);
	reset_test();
	use_real_mutex();
	expect(run_entry(), MEMORY_CLEANER_EXIT_SUCCESS);
	assert(test.popup_count == 1 && test.mutex_closes == 1);
	printf("PASS: two separate processes contend for the Windows global mutex and a later run can proceed (%s ACL)\n",
		test.use_production_acl ? "production" : "test");
	return 0;
}
