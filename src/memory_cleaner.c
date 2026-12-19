// Memory Cleaner, derived from Mem Reduct.
// Copyright (c) 2011-2025 Henry++

#include "routine.h"
#include "memory_cleaner.h"

static const ULONG cleaning_order[] = {
	REDUCT_WORKING_SET,
	REDUCT_SYSTEM_FILE_CACHE,
	REDUCT_MODIFIED_LIST,
	REDUCT_STANDBY_LIST,
	REDUCT_STANDBY_PRIORITY0_LIST,
	REDUCT_MODIFIED_FILE_CACHE,
	REDUCT_REGISTRY_CACHE,
	REDUCT_COMBINE_MEMORY_LISTS,
};

C_ASSERT (RTL_NUMBER_OF (cleaning_order) == MEMORY_CLEANER_OPERATION_COUNT);

static VOID memory_cleaner_sample (
	_Out_ MEMORY_CLEANER_SAMPLE* sample
	)
{
	MEMORYSTATUSEX state = {0};

	ZeroMemory (sample, sizeof (*sample));
	state.dwLength = sizeof (state);

	if (!GlobalMemoryStatusEx (&state))
	{
		sample->error = GetLastError ();

		if (sample->error == ERROR_SUCCESS)
			sample->error = ERROR_GEN_FAILURE;

		return;
	}

	if (!state.ullTotalPhys || state.ullAvailPhys > state.ullTotalPhys || state.ullTotalPhys > INT64_MAX)
	{
		sample->error = ERROR_INVALID_DATA;
		return;
	}

	sample->total_bytes = state.ullTotalPhys;
	sample->available_bytes = state.ullAvailPhys;
	sample->used_bytes = state.ullTotalPhys - state.ullAvailPhys;
}

static NTSTATUS memory_cleaner_open_file (
	_In_ PUNICODE_STRING name,
	_In_ ACCESS_MASK access,
	_Out_ PHANDLE handle
	)
{
	OBJECT_ATTRIBUTES attributes;
	IO_STATUS_BLOCK io_status;

	InitializeObjectAttributes (&attributes, name, OBJ_CASE_INSENSITIVE, NULL, NULL);

	return NtCreateFile (
		handle,
		access | SYNCHRONIZE,
		&attributes,
		&io_status,
		NULL,
		FILE_ATTRIBUTE_NORMAL,
		FILE_SHARE_READ | FILE_SHARE_WRITE,
		FILE_OPEN,
		FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
		NULL,
		0
		);
}

static NTSTATUS memory_cleaner_close_file (
	_In_ HANDLE handle,
	_In_ NTSTATUS status
	)
{
	NTSTATUS close_status = NtClose (handle);

	if (NT_SUCCESS (status) && !NT_SUCCESS (close_status))
		return close_status;

	return status;
}

static NTSTATUS memory_cleaner_flush_mount_points (
	_In_ PMOUNTMGR_MOUNT_POINTS points
	)
{
	const ULONG entries_offset = FIELD_OFFSET (MOUNTMGR_MOUNT_POINTS, MountPoints);
	NTSTATUS status = STATUS_SUCCESS;
	ULONG volumes = 0;

	if (points->Size < entries_offset ||
		points->NumberOfMountPoints > (points->Size - entries_offset) / sizeof (MOUNTMGR_MOUNT_POINT))
	{
		return STATUS_INVALID_BUFFER_SIZE;
	}

	for (ULONG i = 0; i < points->NumberOfMountPoints; ++i)
	{
		const MOUNTMGR_MOUNT_POINT* point = &points->MountPoints[i];
		const ULONG offset = point->SymbolicLinkNameOffset;
		const USHORT length = point->SymbolicLinkNameLength;
		UNICODE_STRING name;
		HANDLE volume;
		NTSTATUS volume_status;

		if (!length)
			continue;

		if (offset > points->Size || length > points->Size - offset ||
			offset % sizeof (WCHAR) || length % sizeof (WCHAR))
		{
			if (NT_SUCCESS (status))
				status = STATUS_INVALID_BUFFER_SIZE;

			continue;
		}

		name.Length = length;
		name.MaximumLength = length;
		name.Buffer = PTR_ADD_OFFSET (points, offset);

		if (!MOUNTMGR_IS_VOLUME_NAME (&name))
			continue;

		++volumes;
		volume_status = memory_cleaner_open_file (&name, FILE_WRITE_DATA, &volume);

		if (NT_SUCCESS (volume_status))
		{
			volume_status = _r_fs_flushfile (volume);
			volume_status = memory_cleaner_close_file (volume, volume_status);
		}

		if (!NT_SUCCESS (volume_status) && NT_SUCCESS (status))
			status = volume_status;
	}

	if (!volumes && NT_SUCCESS (status))
		return STATUS_NOT_FOUND;

	return status;
}

static NTSTATUS memory_cleaner_flush_volume_cache (VOID)
{
	PMOUNTMGR_MOUNT_POINTS points = NULL;
	UNICODE_STRING name;
	HANDLE manager;
	NTSTATUS status;

	RtlInitUnicodeString (&name, MOUNTMGR_DEVICE_NAME);
	status = memory_cleaner_open_file (&name, FILE_READ_ATTRIBUTES, &manager);

	if (!NT_SUCCESS (status))
		return status;

	status = _r_fs_getvolumemountpoints (manager, &points);

	if (NT_SUCCESS (status))
		status = points ? memory_cleaner_flush_mount_points (points) : STATUS_INVALID_BUFFER_SIZE;

	if (points)
		_r_mem_free (points);

	return memory_cleaner_close_file (manager, status);
}

static NTSTATUS memory_cleaner_set_memory_list (
	_In_ SYSTEM_MEMORY_LIST_COMMAND command
	)
{
	return NtSetSystemInformation (SystemMemoryListInformation, &command, sizeof (command));
}

static NTSTATUS memory_cleaner_apply (
	_In_ ULONG mask
	)
{
	switch (mask)
	{
		case REDUCT_WORKING_SET:
			return memory_cleaner_set_memory_list (MemoryEmptyWorkingSets);

		case REDUCT_SYSTEM_FILE_CACHE:
		{
			SYSTEM_FILECACHE_INFORMATION cache = {0};

			cache.MinimumWorkingSet = MAXSIZE_T;
			cache.MaximumWorkingSet = MAXSIZE_T;

			return NtSetSystemInformation (SystemFileCacheInformationEx, &cache, sizeof (cache));
		}

		case REDUCT_MODIFIED_LIST:
			return memory_cleaner_set_memory_list (MemoryFlushModifiedList);

		case REDUCT_STANDBY_LIST:
			return memory_cleaner_set_memory_list (MemoryPurgeStandbyList);

		case REDUCT_STANDBY_PRIORITY0_LIST:
			return memory_cleaner_set_memory_list (MemoryPurgeLowPriorityStandbyList);

		case REDUCT_MODIFIED_FILE_CACHE:
			return memory_cleaner_flush_volume_cache ();

		case REDUCT_REGISTRY_CACHE:
			return NtSetSystemInformation (SystemRegistryReconciliationInformation, NULL, 0);

		case REDUCT_COMBINE_MEMORY_LISTS:
		{
			MEMORY_COMBINE_INFORMATION_EX combine = {0};

			return NtSetSystemInformation (SystemCombinePhysicalMemoryInformation, &combine, sizeof (combine));
		}
	}

	return STATUS_INVALID_PARAMETER;
}

static BOOL memory_cleaner_supports_operation (
	_In_ ULONG mask,
	_In_ const RTL_OSVERSIONINFOEXW* version
	)
{
	if (mask == REDUCT_REGISTRY_CACHE)
		return version->dwMajorVersion > 6 || (version->dwMajorVersion == 6 && version->dwMinorVersion >= 3);

	if (mask == REDUCT_COMBINE_MEMORY_LISTS)
		return version->dwMajorVersion >= 10;

	return TRUE;
}

VOID memory_cleaner_run (
	_In_ ULONG mask,
	_In_opt_ MEMORY_CLEANER_PROGRESS_CALLBACK progress,
	_In_opt_ PVOID context,
	_Out_ MEMORY_CLEANER_RESULT* result
	)
{
	const ULONG version_guarded = REDUCT_REGISTRY_CACHE | REDUCT_COMBINE_MEMORY_LISTS;
	RTL_OSVERSIONINFOEXW version = {0};
	NTSTATUS version_status = STATUS_SUCCESS;
	ULONG total = 2;
	ULONG completed = 0;

	ZeroMemory (result, sizeof (*result));
	mask &= REDUCT_MASK_ALL;

	for (ULONG i = 0; i < RTL_NUMBER_OF (cleaning_order); ++i)
	{
		if (mask & cleaning_order[i])
			++total;
	}

	if (progress)
		progress (context, MemoryCleanerSampleBefore, 0, completed, total);

	memory_cleaner_sample (&result->before);
	++completed;

	if (mask & version_guarded)
	{
		version.dwOSVersionInfoSize = sizeof (version);
		version_status = RtlGetVersion (&version);
	}

	for (ULONG i = 0; i < RTL_NUMBER_OF (cleaning_order); ++i)
	{
		const ULONG operation = cleaning_order[i];
		MEMORY_CLEANER_OPERATION_RESULT* entry;

		if (!(mask & operation))
			continue;

		if (progress)
			progress (context, MemoryCleanerClean, operation, completed, total);

		entry = &result->operations[result->operation_count++];
		entry->mask = operation;
		++completed;

		if ((operation & version_guarded) && !NT_SUCCESS (version_status))
		{
			entry->status = version_status;
			result->failed_mask |= operation;
			continue;
		}

		if (!memory_cleaner_supports_operation (operation, &version))
		{
			entry->status = STATUS_NOT_SUPPORTED;
			result->skipped_mask |= operation;
			continue;
		}

		entry->status = memory_cleaner_apply (operation);

		if (NT_SUCCESS (entry->status))
			result->succeeded_mask |= operation;
		else
			result->failed_mask |= operation;
	}

	if (progress)
		progress (context, MemoryCleanerSampleAfter, 0, completed, total);

	memory_cleaner_sample (&result->after);
	++completed;

	if (result->before.error == ERROR_SUCCESS && result->after.error == ERROR_SUCCESS)
	{
		result->available_change_bytes = (LONGLONG)result->after.available_bytes - (LONGLONG)result->before.available_bytes;
		result->available_change_valid = TRUE;
	}

	if (progress)
		progress (context, MemoryCleanerFinished, 0, completed, total);
}
