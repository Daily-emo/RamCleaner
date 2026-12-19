#include <windows.h>
#include <commctrl.h>
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <wchar.h>

#include "result_popup.h"

#define TEST_WINDOW ((HWND)(ULONG_PTR)1)
#define RELEASE_TEXT L"\u91CA\u653E\u5185\u5B58 "
#define MB (1024LL * 1024)
#define GB (1024LL * MB)

static PCWSTR expected_content;
static BOOL click_manually;
static UINT dialog_count;
static UINT timer_click_count;

static LRESULT WINAPI test_send_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	assert(window == TEST_WINDOW && message == TDM_CLICK_BUTTON && wparam == IDOK && lparam == 0);
	++timer_click_count;
	return 0;
}

static HRESULT WINAPI test_task_dialog(const TASKDIALOGCONFIG* config, int* pressed, int* radio, BOOL* verified)
{
	UNREFERENCED_PARAMETER(pressed);
	UNREFERENCED_PARAMETER(radio);
	UNREFERENCED_PARAMETER(verified);

	++dialog_count;
	assert(config->cbSize == sizeof(*config) && (config->dwFlags & TDF_CALLBACK_TIMER));
	assert(wcscmp(config->pszWindowTitle, L"\u5185\u5B58\u6E05\u7406") == 0);
	assert(config->pszMainIcon == TD_INFORMATION_ICON);
	assert(config->cButtons == 1 && config->pButtons[0].nButtonID == IDOK);
	assert(wcscmp(config->pButtons[0].pszButtonText, L"\u786E\u5B9A") == 0);
	assert(config->nDefaultButton == IDOK);
	assert(wcscmp(config->pszContent, expected_content) == 0);

	assert(config->pfCallback(TEST_WINDOW, TDN_TIMER, 2999, 0, config->lpCallbackData) == S_OK);
	assert(timer_click_count == 0);
	if (click_manually)
	{
		assert(config->pfCallback(TEST_WINDOW, TDN_BUTTON_CLICKED, IDOK, 0, config->lpCallbackData) == S_OK);
		assert(timer_click_count == 0);
	}
	else
	{
		assert(config->pfCallback(TEST_WINDOW, TDN_TIMER, 3000, 0, config->lpCallbackData) == S_OK);
		assert(timer_click_count == 1);
	}
	return S_OK;
}

#define SendMessageW test_send_message
#define TaskDialogIndirect test_task_dialog
#include "result_popup.c"

int main(void)
{
	static const struct
	{
		LONGLONG bytes;
		PCWSTR text;
	} cases[] = {
		{LLONG_MIN, RELEASE_TEXT L"0 MB"},
		{0, RELEASE_TEXT L"0 MB"},
		{512 * MB, RELEASE_TEXT L"512 MB"},
		{129 * MB + 3 * MB / 8, RELEASE_TEXT L"129.38 MB"},
		{GB - 1, RELEASE_TEXT L"1 GB"},
		{GB, RELEASE_TEXT L"1 GB"},
		{GB + GB / 2, RELEASE_TEXT L"1.5 GB"},
		{LLONG_MAX, RELEASE_TEXT L"8589934592 GB"}
	};

	for (UINT i = 0; i < ARRAYSIZE(cases); ++i)
	{
		expected_content = cases[i].text;
		click_manually = i == 0;
		dialog_count = 0;
		timer_click_count = 0;
		memory_cleaner_show_result(cases[i].bytes);
		assert(dialog_count == 1);
	}
	puts("PASS: native result title, icon, OK and three-second timeout; adaptive MB/GB formatting");
	return 0;
}
