/*
 * imehook.dll -- guikeys' way of making a real IMM composition commit.
 *
 * IMM input contexts belong to the process that owns the window: asking for
 * another process's context just returns NULL. This DLL is therefore put into
 * the editor with a thread hook, where ImmGetContext() works, subclasses the
 * window for the lifetime of the test process, and answers guikeys' private
 * message by completing the composition strings guikeys wrote to a temp file.
 *
 * While it completes one, it swallows the WM_IME_CHAR messages DefWindowProc
 * synthesises from WM_IME_COMPOSITION. That is not cheating the editor: it is
 * the case being tested. A commit carries its result in GCS_RESULTSTR, and an
 * IME is not obliged to keep the legacy per-character path alive for it.
 */
#include <windows.h>
#include <imm.h>
#include <stdio.h>

#define MSG_INIT	(WM_APP + 730)
#define MSG_COMMIT	(WM_APP + 731)
#define MAX_UNITS	32

static WNDPROC	oldproc;
static int		committing;

static void
logline(const char *s)
{
	char	path[MAX_PATH];
	FILE	*fp;

	if (GetTempPathA(sizeof(path), path) == 0)
		return;
	sprintf(path + strlen(path), "jvim-imehook-%lu.log",
							(unsigned long)GetCurrentProcessId());
	if ((fp = fopen(path, "a")) != NULL)
	{
		fprintf(fp, "%s\n", s);
		fclose(fp);
	}
}

/*
 * Entry index in the file guikeys wrote: a DWORD count, then for each entry a
 * DWORD length in UTF-16 units and the units themselves.
 */
static void
commit(HWND hwnd, int index)
{
	char			path[MAX_PATH];
	FILE			*fp;
	DWORD			count, len, i;
	WCHAR			text[MAX_UNITS];
	BYTE			attr[MAX_UNITS];
	HIMC			himc;

	if (GetTempPathA(sizeof(path), path) == 0)
		return;
	sprintf(path + strlen(path), "jvim-imehook-%lu.bin",
							(unsigned long)GetCurrentProcessId());
	if ((fp = fopen(path, "rb")) == NULL)
	{
		logline("no commit file");
		return;
	}
	if (fread(&count, sizeof(count), 1, fp) != 1 || index < 0 || index >= (int)count)
	{
		fclose(fp);
		logline("bad commit index");
		return;
	}
	for (i = 0; i <= (DWORD)index; i++)
	{
		if (fread(&len, sizeof(len), 1, fp) != 1 || len == 0 || len > MAX_UNITS
				|| fread(text, sizeof(WCHAR), len, fp) != len)
		{
			fclose(fp);
			logline("bad commit entry");
			return;
		}
	}
	fclose(fp);
	for (i = 0; i < len; i++)
		attr[i] = ATTR_INPUT;
	if ((himc = ImmGetContext(hwnd)) == NULL)
	{
		logline("no input context");
		return;
	}
	committing = TRUE;
	ImmSetCompositionStringW(himc, SCS_SETSTR, text, len * sizeof(WCHAR),
								attr, len);
	ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
	committing = FALSE;
	ImmReleaseContext(hwnd, himc);
}

static LRESULT CALLBACK
subproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (msg == MSG_COMMIT)
	{
		commit(hwnd, (int)lParam);
		return 0;
	}
	if (msg == MSG_INIT)
		return 0;
	if (msg == WM_IME_CHAR && committing)
		return 0;
	return CallWindowProcW(oldproc, hwnd, msg, wParam, lParam);
}

__declspec(dllexport) LRESULT CALLBACK
hp(int code, WPARAM wParam, LPARAM lParam)
{
	if (code >= 0)
	{
		CWPSTRUCT	*cwp = (CWPSTRUCT *)lParam;

		if (oldproc == NULL && cwp->message == MSG_INIT)
		{
			oldproc = (WNDPROC)SetWindowLongPtrW(cwp->hwnd, GWLP_WNDPROC,
														(LONG_PTR)subproc);
			logline("subclassed");
		}
	}
	return CallNextHookEx(NULL, code, wParam, lParam);
}
