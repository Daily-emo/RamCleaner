#include "routine.h"
#include "memory_cleaner.h"

typedef struct _TEST_MOUNT_POINTS
{
	ULONG size;
	ULONG count;
	MOUNTMGR_MOUNT_POINT points[2];
	WCHAR names[2][49];
} TEST_MOUNT_POINTS;

static const WCHAR volume_names[][49] = {
	L"\\??\\Volume{00000000-0000-0000-0000-000000000001}",
	L"\\??\\Volume{00000000-0000-0000-0000-000000000002}",
};

static const ULONG default_order[] = {
	REDUCT_WORKING_SET, REDUCT_SYSTEM_FILE_CACHE, REDUCT_STANDBY_PRIORITY0_LIST,
	REDUCT_MODIFIED_FILE_CACHE, REDUCT_REGISTRY_CACHE, REDUCT_COMBINE_MEMORY_LISTS,
};

static TEST_MOUNT_POINTS mounts;
static ULONG native_order[MEMORY_CLEANER_OPERATION_COUNT];
static ULONG native_count, sample_count, flush_count, close_count, free_count, progress_count, open_count;
static ULONG target_major;
static DWORD first_sample_error;
static NTSTATUS first_flush_error, first_close_error, version_error;
static BOOL invalid_after_sample;

static void reset_test(void)
{
	ZeroMemory(&mounts, sizeof(mounts));
	mounts.size = sizeof(mounts);
	mounts.count = RTL_NUMBER_OF(mounts.points);

	for (ULONG i = 0; i < mounts.count; ++i)
	{
		mounts.points[i].SymbolicLinkNameOffset = FIELD_OFFSET(TEST_MOUNT_POINTS, names) + i * (ULONG)sizeof(mounts.names[0]);
		mounts.points[i].SymbolicLinkNameLength = 48 * sizeof(WCHAR);
		memcpy(mounts.names[i], volume_names[i], sizeof(volume_names[i]));
	}

	native_count = sample_count = flush_count = close_count = free_count = progress_count = open_count = 0;
	target_major = 10;
	first_sample_error = ERROR_SUCCESS;
	first_flush_error = first_close_error = version_error = STATUS_SUCCESS;
	invalid_after_sample = FALSE;
}

static void record_operation(ULONG operation)
{
	assert(native_count < RTL_NUMBER_OF(native_order));
	native_order[native_count++] = operation;
}

static BOOL WINAPI test_sample(LPMEMORYSTATUSEX sample)
{
	ULONG index = sample_count++;
	assert(index < 2 && sample->dwLength == sizeof(*sample));

	if (!index && first_sample_error)
	{
		SetLastError(first_sample_error);
		return FALSE;
	}

	sample->ullTotalPhys = 16384;
	sample->ullAvailPhys = index ? 4096 : 6144;
	if (index && invalid_after_sample)
		sample->ullAvailPhys = sample->ullTotalPhys + 1;
	return TRUE;
}

static NTSTATUS NTAPI test_version(PRTL_OSVERSIONINFOEXW version)
{
	assert(version->dwOSVersionInfoSize == sizeof(*version));
	version->dwMajorVersion = target_major;
	version->dwMinorVersion = target_major == 6 ? 1 : 0;
	return version_error;
}

static NTSTATUS NTAPI test_set_information(SYSTEM_INFORMATION_CLASS type, PVOID buffer, ULONG length)
{
	switch (type)
	{
		case SystemMemoryListInformation:
			assert(length == sizeof(SYSTEM_MEMORY_LIST_COMMAND));
			switch (*(SYSTEM_MEMORY_LIST_COMMAND*)buffer)
			{
				case MemoryEmptyWorkingSets: record_operation(REDUCT_WORKING_SET); break;
				case MemoryFlushModifiedList: record_operation(REDUCT_MODIFIED_LIST); break;
				case MemoryPurgeStandbyList: record_operation(REDUCT_STANDBY_LIST); break;
				case MemoryPurgeLowPriorityStandbyList: record_operation(REDUCT_STANDBY_PRIORITY0_LIST); break;
				default: return STATUS_INVALID_PARAMETER;
			}
			break;
		case SystemFileCacheInformationEx:
		{
			SYSTEM_FILECACHE_INFORMATION* cache = buffer;
			assert(length == sizeof(*cache));
			assert(cache->MinimumWorkingSet == MAXSIZE_T && cache->MaximumWorkingSet == MAXSIZE_T);
			record_operation(REDUCT_SYSTEM_FILE_CACHE);
			break;
		}
		case SystemRegistryReconciliationInformation:
			assert(!buffer && !length);
			record_operation(REDUCT_REGISTRY_CACHE);
			break;
		case SystemCombinePhysicalMemoryInformation:
		{
			MEMORY_COMBINE_INFORMATION_EX expected = {0};
			assert(length == sizeof(expected));
			assert(!memcmp(buffer, &expected, sizeof(expected)));
			record_operation(REDUCT_COMBINE_MEMORY_LISTS);
			break;
		}
		default: return STATUS_INVALID_PARAMETER;
	}
	return STATUS_SUCCESS;
}

static NTSTATUS NTAPI test_open(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
	PIO_STATUS_BLOCK io_status, PLARGE_INTEGER allocation, ULONG file_attributes, ULONG shares,
	ULONG disposition, ULONG options, PVOID extended, ULONG extended_length)
{
	assert(io_status && !allocation && !extended && !extended_length);
	assert(file_attributes == FILE_ATTRIBUTE_NORMAL);
	assert(shares == (FILE_SHARE_READ | FILE_SHARE_WRITE));
	assert(disposition == FILE_OPEN && options == (FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT));

	if (!open_count)
	{
		assert(access == (SYNCHRONIZE | FILE_READ_ATTRIBUTES));
		assert(!wcscmp(attributes->ObjectName->Buffer, MOUNTMGR_DEVICE_NAME));
	}
	else
	{
		assert(access == (SYNCHRONIZE | FILE_WRITE_DATA));
		assert(MOUNTMGR_IS_VOLUME_NAME(attributes->ObjectName));
	}

	*handle = (HANDLE)(ULONG_PTR)(++open_count);
	return STATUS_SUCCESS;
}

static NTSTATUS test_mounts(HANDLE handle, PMOUNTMGR_MOUNT_POINTS* out)
{
	assert(handle == (HANDLE)(ULONG_PTR)1);
	record_operation(REDUCT_MODIFIED_FILE_CACHE);
	*out = (PMOUNTMGR_MOUNT_POINTS)&mounts;
	return STATUS_SUCCESS;
}

static NTSTATUS test_flush(HANDLE handle)
{
	assert((ULONG_PTR)handle >= 2 && (ULONG_PTR)handle <= 3);
	return flush_count++ == 0 ? first_flush_error : STATUS_SUCCESS;
}

static NTSTATUS NTAPI test_close(HANDLE handle)
{
	++close_count;
	return handle == (HANDLE)(ULONG_PTR)2 ? first_close_error : STATUS_SUCCESS;
}

static void test_free(PVOID buffer)
{
	assert(buffer == &mounts);
	++free_count;
}

#define GlobalMemoryStatusEx test_sample
#define RtlGetVersion test_version
#define NtSetSystemInformation test_set_information
#define NtCreateFile test_open
#define _r_fs_getvolumemountpoints test_mounts
#define _r_fs_flushfile test_flush
#define NtClose test_close
#define _r_mem_free test_free
#include "memory_cleaner.c"

static void CALLBACK test_progress(PVOID context, MEMORY_CLEANER_STAGE stage, ULONG mask, ULONG completed, ULONG total)
{
	assert(context == &progress_count && total == 8);
	assert(completed == progress_count);
	++progress_count;
	if (!completed)
		assert(stage == MemoryCleanerSampleBefore && !mask);
	else if (completed <= RTL_NUMBER_OF(default_order))
		assert(stage == MemoryCleanerClean && mask == default_order[completed - 1]);
	else if (completed < total)
		assert(stage == MemoryCleanerSampleAfter && !mask);
	else
		assert(stage == MemoryCleanerFinished && !mask);
}

int main(void)
{
	MEMORY_CLEANER_RESULT result;
	const ULONG guarded = REDUCT_REGISTRY_CACHE | REDUCT_COMBINE_MEMORY_LISTS;
	const ULONG volume = REDUCT_MODIFIED_FILE_CACHE;

	C_ASSERT(REDUCT_MASK_DEFAULT == 0xE7);
	C_ASSERT((REDUCT_MASK_DEFAULT & REDUCT_MASK_FREEZES) == 0);

	reset_test();
	memory_cleaner_run(REDUCT_MASK_DEFAULT, test_progress, &progress_count, &result);
	assert(result.succeeded_mask == 0xE7 && !result.failed_mask && !result.skipped_mask);
	assert(result.operation_count == 6 && native_count == 6 && progress_count == 9);
	assert(!memcmp(native_order, default_order, sizeof(default_order)));
	assert(result.before.total_bytes == 16384 && result.before.used_bytes == 10240);
	assert(result.available_change_valid && result.available_change_bytes == -2048);
	assert(open_count == 3 && flush_count == 2 && close_count == 3 && free_count == 1);
	puts("PASS: six ordered default operations, progress, two valid samples and signed delta");

	reset_test();
	first_flush_error = STATUS_ACCESS_DENIED;
	memory_cleaner_run(REDUCT_MASK_DEFAULT, NULL, NULL, &result);
	assert(result.failed_mask == volume && result.operations[3].status == STATUS_ACCESS_DENIED);
	assert(native_count == 6 && flush_count == 2 && close_count == 3 && free_count == 1);
	puts("PASS: first volume failure is preserved and later operations still execute");

	reset_test();
	first_close_error = STATUS_INVALID_HANDLE;
	memory_cleaner_run(volume, NULL, NULL, &result);
	assert(result.failed_mask == volume && result.operations[0].status == STATUS_INVALID_HANDLE);
	assert(flush_count == 2 && close_count == 3);
	puts("PASS: native handle close failure is recorded");

	reset_test();
	mounts.points[0].SymbolicLinkNameOffset = mounts.size;
	memory_cleaner_run(volume, NULL, NULL, &result);
	assert(result.failed_mask == volume && result.operations[0].status == STATUS_INVALID_BUFFER_SIZE);
	assert(flush_count == 1 && close_count == 2 && free_count == 1);
	puts("PASS: malformed volume entry is rejected and the next entry is processed");

	reset_test();
	first_sample_error = ERROR_NOT_SUPPORTED;
	invalid_after_sample = TRUE;
	memory_cleaner_run(REDUCT_WORKING_SET, NULL, NULL, &result);
	assert(result.before.error == ERROR_NOT_SUPPORTED && result.after.error == ERROR_INVALID_DATA);
	assert(!result.available_change_valid && result.succeeded_mask == REDUCT_WORKING_SET);
	puts("PASS: failed samples do not publish a memory delta");

	reset_test();
	target_major = 6;
	memory_cleaner_run(REDUCT_MASK_DEFAULT, NULL, NULL, &result);
	assert(result.skipped_mask == guarded && result.succeeded_mask == (0xE7 & ~guarded));
	assert(!result.failed_mask && native_count == 4);
	reset_test();
	version_error = STATUS_UNSUCCESSFUL;
	memory_cleaner_run(guarded, NULL, NULL, &result);
	assert(result.failed_mask == guarded && !native_count);
	puts("PASS: Windows version guards and NTSTATUS failures are recorded");
	return 0;
}
