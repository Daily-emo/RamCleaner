// RamCleaner, derived from Mem Reduct.

#include "result_popup.h"
#include <commctrl.h>
#include <wchar.h>

static ULONGLONG memory_cleaner_round_amount (
	_In_ ULONGLONG bytes,
	_In_ ULONGLONG unit
	)
{
	// Round to the nearest hundredth without multiplying the full byte count.
	return (bytes / unit) * 100 + ((bytes % unit) * 100 + unit / 2) / unit;
}

static HRESULT CALLBACK memory_cleaner_result_callback (
	_In_ HWND window,
	_In_ UINT notification,
	_In_ WPARAM elapsed,
	_In_ LPARAM details,
	_In_ LONG_PTR context
	)
{
	UNREFERENCED_PARAMETER (details);
	UNREFERENCED_PARAMETER (context);

	if (notification == TDN_TIMER && elapsed >= 3000)
		SendMessageW (window, TDM_CLICK_BUTTON, IDOK, 0);

	return S_OK;
}

VOID memory_cleaner_show_result (
	_In_ LONGLONG available_change_bytes
	)
{
	const ULONGLONG bytes_per_mb = 1024ULL * 1024ULL;
	const ULONGLONG bytes = available_change_bytes > 0 ? (ULONGLONG)available_change_bytes : 0;
	const TASKDIALOG_BUTTON button = {IDOK, L"确定"};
	TASKDIALOGCONFIG dialog = {0};
	WCHAR text[64];
	PCWSTR unit = L"MB";
	ULONGLONG amount = memory_cleaner_round_amount (bytes, bytes_per_mb);
	unsigned int fraction;

	if (amount >= 1024 * 100)
	{
		unit = L"GB";
		amount = memory_cleaner_round_amount (bytes, bytes_per_mb * 1024);
	}

	fraction = (unsigned int)(amount % 100);

	if (!fraction)
		swprintf_s (text, ARRAYSIZE (text), L"释放内存 %llu %ls", amount / 100, unit);
	else if (fraction % 10 == 0)
		swprintf_s (text, ARRAYSIZE (text), L"释放内存 %llu.%u %ls", amount / 100, fraction / 10, unit);
	else
		swprintf_s (text, ARRAYSIZE (text), L"释放内存 %llu.%02u %ls", amount / 100, fraction, unit);

	dialog.cbSize = sizeof (dialog);
	dialog.dwFlags = TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
	dialog.pszWindowTitle = L"内存清理";
	dialog.pszMainIcon = TD_INFORMATION_ICON;
	dialog.pszContent = text;
	dialog.cButtons = 1;
	dialog.pButtons = &button;
	dialog.nDefaultButton = IDOK;
	dialog.pfCallback = memory_cleaner_result_callback;

	TaskDialogIndirect (&dialog, NULL, NULL, NULL);
}
