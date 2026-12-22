/*
 * guikeys.exe -- drive the JVim Win32 GUI build without a keyboard.
 *
 *   guikeys.exe keys.txt jvim32w.exe file
 *
 * Starts the editor, waits for its window, then posts WM_KEYDOWN for the
 * special keys and WM_CHAR for text, which is how the real keyboard reaches
 * the same handlers (see WM_KEYDOWN / WM_CHAR in winjnt.c).  The key spec is
 * the one feedkeys.exe reads, except that <uNNNN> sends one UTF-16 unit, which
 * is what the Unicode window gets from the IME, <mNNNN> sends the same unit as
 * WM_IME_CHAR, and <cNNNN...> completes a real IMM composition holding those
 * UTF-16 units. The last one uses imehook.dll: an input context belongs to the
 * editor's process, so it cannot be driven from this one directly.
 *
 * With "-shot <file.bmp>" the window's client area is saved as a bitmap once the
 * keys have gone in and the editor is then left alone. That is the only way to
 * see what the GUI actually drew: it paints from its own screen array with
 * ExtTextOutW, so nothing about the layout can be told from the buffer contents.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "windesk.h"

static HWND	hwnd;
static DWORD	wanted_pid;

static BOOL CALLBACK own_window(HWND win, LPARAM lp)
{
	WCHAR	cls[32];
	DWORD	pid;

	(void)lp;
	GetWindowThreadProcessId(win, &pid);
	if (pid == wanted_pid && GetClassNameW(win, cls, sizeof(cls) / sizeof(cls[0]))
			&& lstrcmpW(cls, L"JVim") == 0)
	{
		hwnd = win;
		return FALSE;
	}
	return TRUE;
}

#define MSG_IME_INIT	(WM_APP + 730)
#define MSG_IME_COMMIT	(WM_APP + 731)
#define MAX_COMMITS		16
#define MAX_COMMIT_UNITS	32

static WCHAR	ime_text[MAX_COMMITS][MAX_COMMIT_UNITS];
static int		ime_len[MAX_COMMITS];
static int		ime_count;
static HHOOK	ime_hook;
static char		ime_file[MAX_PATH];
static DWORD	ime_pid;

static void spec_key(WORD vk)
{
	PostMessageW(hwnd, WM_KEYDOWN, vk, (MapVirtualKey(vk, 0) << 16) | 1);
	Sleep(15);
	PostMessageW(hwnd, WM_KEYUP, vk, (MapVirtualKey(vk, 0) << 16) | 0xC0000001);
	Sleep(15);
}

static void text_key(unsigned char c)
{
	PostMessageW(hwnd, WM_CHAR, c, 1);
	Sleep(15);
}

static int hexval(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/*
 * The composition strings for the hook, in the file it reads in the editor's
 * process. Entries are append-only, so an index posted once stays valid when
 * a later one is added.
 */
static int write_ime_file(void)
{
	FILE	*fp;
	DWORD	count = (DWORD)ime_count;
	int		i;
	DWORD	len;

	if (ime_file[0] == '\0')
	{
		if (GetTempPathA(sizeof(ime_file), ime_file) == 0)
			return FALSE;
		sprintf(ime_file + strlen(ime_file), "jvim-imehook-%lu.bin",
										(unsigned long)ime_pid);
	}
	if ((fp = fopen(ime_file, "wb")) == NULL)
		return FALSE;
	fwrite(&count, sizeof(count), 1, fp);
	for (i = 0; i < ime_count; i++)
	{
		len = (DWORD)ime_len[i];
		fwrite(&len, sizeof(len), 1, fp);
		fwrite(ime_text[i], sizeof(WCHAR), len, fp);
	}
	fclose(fp);
	return TRUE;
}

/*
 * Put imehook.dll into the editor's thread. The first message is only there
 * to make the hook run; the hook subclasses the window when it sees it.
 */
static int install_ime_hook(void)
{
	char		path[MAX_PATH], *slash;
	HMODULE		dll;
	HOOKPROC	proc;
	DWORD		tid;

	if (ime_hook != NULL)
		return TRUE;
	if (GetModuleFileNameA(NULL, path, sizeof(path)) == 0
			|| (slash = strrchr(path, '\\')) == NULL)
		return FALSE;
	strcpy(slash + 1, "imehook.dll");
	if ((dll = LoadLibraryA(path)) == NULL)
		return FALSE;
	if ((proc = (HOOKPROC)GetProcAddress(dll, "hp")) == NULL)
		return FALSE;
	tid = GetWindowThreadProcessId(hwnd, &ime_pid);
	if ((ime_hook = SetWindowsHookExA(WH_CALLWNDPROC, proc, dll, tid)) == NULL)
		return FALSE;
	SendMessageW(hwnd, MSG_IME_INIT, 0, 0);
	return TRUE;
}

static void remove_ime_hook(void)
{
	if (ime_hook != NULL)
		UnhookWindowsHookEx(ime_hook);
	if (ime_file[0] != '\0')
		DeleteFileA(ime_file);
}

static int add_ime_commit(const char *hex)
{
	int		i, len = strlen(hex) / 4, hi;
	int		idx;

	if (strlen(hex) % 4 != 0 || len == 0 || len > MAX_COMMIT_UNITS
									|| ime_count >= MAX_COMMITS)
		return -1;
	idx = ime_count;
	for (i = 0; i < len * 4; i++)
		if (hexval(hex[i]) < 0)
			return -1;
	for (i = 0; i < len; i++)
	{
		hi = (hexval(hex[i * 4]) << 12) | (hexval(hex[i * 4 + 1]) << 8)
				| (hexval(hex[i * 4 + 2]) << 4) | hexval(hex[i * 4 + 3]);
		ime_text[idx][i] = (WCHAR)hi;
	}
	ime_len[idx] = len;
	ime_count++;
	return idx;
}

static int ime_commit(const char *hex)
{
	int		idx = add_ime_commit(hex);

	if (idx < 0)
		return -1;
	GetWindowThreadProcessId(hwnd, &ime_pid);
	if (!write_ime_file() || !install_ime_hook())
		return -1;
	SendMessageW(hwnd, MSG_IME_COMMIT, 0, idx);
	Sleep(15);
	return idx;
}

/*
 * Wait for the editor to stop working, rather than for a length of time.
 *
 * Its CPU time stops moving once it has read its rc and is sitting in the
 * message loop with nothing to do, and that is the moment a posted key is
 * safe. How long it takes depends on what the rc sources -- nothing, or thirty
 * rule files -- so no fixed sleep is right for both, and the one that was here
 * was right for one of them about ninety-nine times in a hundred.
 *
 * SendMessage instead of PostMessage looks like the real answer and is not: it
 * waits for the window procedure, and with the keys arriving that way the
 * editor stops taking them at all. Tried, measured, three cases dead.
 */
static void wait_idle(HANDLE proc)
{
	/*
	 * "Stopped" and not "exactly equal": an editor with a blinking cursor is
	 * never exactly still, and asking for that turned every one of these into
	 * a twenty second sleep. A caret timer costs microseconds; reading the rc
	 * costs tens of milliseconds, so a millisecond in fifty is a wide gap
	 * between the two.
	 */
	const ULONGLONG	quiet = 10000;		/* 1ms, in 100ns units */
	FILETIME		c, e, k, u;
	ULONGLONG		last = 0, now;
	int				same = 0, i;

	for (i = 0; i < 200; i++)			/* up to 10s */
	{
		if (!GetProcessTimes(proc, &c, &e, &k, &u))
			return;
		now = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime)
			+ (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
		if (i > 0 && now - last < quiet)
		{
			if (++same >= 4)			/* 200ms of nothing much */
				return;
		}
		else
			same = 0;
		last = now;
		Sleep(50);
	}
}

/*
 * Save the window's client area to a 24 bit BMP.
 */
static void shoot(HWND hwnd, const char *path)
{
	RECT				rc;
	HDC					hdcWin, hdcMem;
	HBITMAP				bm, old;
	BITMAPINFOHEADER	bi;
	BITMAPFILEHEADER	bf;
	int					w, h, stride;
	unsigned char		*bits;
	FILE				*fp;

	if (!GetClientRect(hwnd, &rc))
		return;
	w = rc.right - rc.left;
	h = rc.bottom - rc.top;
	if (w <= 0 || h <= 0)
		return;
	stride = ((w * 3) + 3) & ~3;
	hdcWin = GetDC(hwnd);
	hdcMem = CreateCompatibleDC(hdcWin);
	bm = CreateCompatibleBitmap(hdcWin, w, h);
	old = (HBITMAP)SelectObject(hdcMem, bm);
	if (!PrintWindow(hwnd, hdcMem, 1 /* PW_CLIENTONLY */))
		BitBlt(hdcMem, 0, 0, w, h, hdcWin, 0, 0, SRCCOPY);
	SelectObject(hdcMem, old);

	memset(&bi, 0, sizeof(bi));
	bi.biSize = sizeof(bi);
	bi.biWidth = w;
	bi.biHeight = -h;			/* top down */
	bi.biPlanes = 1;
	bi.biBitCount = 24;
	bi.biCompression = BI_RGB;
	if ((bits = malloc((size_t)stride * h)) != NULL
			&& GetDIBits(hdcMem, bm, 0, h, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS)
			&& (fp = fopen(path, "wb")) != NULL)
	{
		memset(&bf, 0, sizeof(bf));
		bf.bfType = 0x4d42;
		bf.bfOffBits = sizeof(bf) + sizeof(bi);
		bf.bfSize = bf.bfOffBits + stride * h;
		bi.biHeight = -h;
		fwrite(&bf, sizeof(bf), 1, fp);
		fwrite(&bi, sizeof(bi), 1, fp);
		fwrite(bits, (size_t)stride * h, 1, fp);
		fclose(fp);
	}
	else
		fprintf(stderr, "cannot save %s\n", path);
	free(bits);
	DeleteObject(bm);
	DeleteDC(hdcMem);
	ReleaseDC(hwnd, hdcWin);
}

int main(int argc, char **argv)
{
	windesk_reexec();		/* out of sight; see windesk.h */
	static char			specbuf[4096];
	const char			*spec;
	char				cmd[2048] = "";
	int					i;
	STARTUPINFO			si;
	PROCESS_INFORMATION	pi;
	DWORD				code = 0;
	FILE				*fp;
	size_t				n;
	const char			*shot = NULL;

	if (argc > 2 && strcmp(argv[1], "-shot") == 0)
	{
		shot = argv[2];
		argv += 2;
		argc -= 2;
	}
	if (argc < 3)
	{
		fprintf(stderr, "usage: guikeys keyfile program [args...]\n");
		return 2;
	}
	if ((fp = fopen(argv[1], "rb")) == NULL)
	{
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 2;
	}
	n = fread(specbuf, 1, sizeof(specbuf) - 1, fp);
	specbuf[n] = '\0';
	fclose(fp);
	while (n > 0 && (specbuf[n - 1] == '\n' || specbuf[n - 1] == '\r'))
		specbuf[--n] = '\0';

	for (i = 2; i < argc; i++)
	{
		if (i > 2)
			strcat(cmd, " ");
		strcat(cmd, argv[i]);
	}
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcess(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
	{
		fprintf(stderr, "cannot start %s: %lu\n", cmd, GetLastError());
		return 2;
	}
	/* Several test editors can be alive after a killed run; take only ours. */
	wanted_pid = pi.dwProcessId;
	for (i = 0; i < 200; i++)		/* up to 10s for the window */
	{
		hwnd = NULL;
		EnumWindows(own_window, 0);
		if (hwnd != NULL)
			break;
		Sleep(50);
	}
	if (hwnd == NULL)
	{
		fprintf(stderr, "no JVim window appeared\n");
		TerminateProcess(pi.hProcess, 1);
		return 2;
	}
	/*
	 * The window appears before the editor is ready for a key: it is still
	 * reading the rc, and a key posted while it is doing that is lost. Not
	 * "delayed" -- lost, and only the first one, so a case reads as though its
	 * second keystroke were its first. With no rc in the work directory that
	 * is a fraction of a second and a fixed sleep covered it nearly always,
	 * which is the worst way for it to be wrong: one case in a hundred runs
	 * fails and nothing explains it. An rc that sources the rule files takes
	 * long enough to lose the key every time, which is how it was finally seen.
	 *
	 * WaitForInputIdle is the usual answer and is not one here: it reports the
	 * process idle as soon as it has been idle once, which happens before the
	 * rc is read. wait_idle() below watches the editor's CPU time instead, and
	 * the first key is still a throwaway on top of that. Escape in normal mode
	 * does nothing -- every case starts there -- so whether it is swallowed or
	 * delivered, what follows is unaffected, and the second wait means the case
	 * does not begin until the editor has digested it.
	 */
	WaitForInputIdle(pi.hProcess, 10000);
	wait_idle(pi.hProcess);
	spec_key(VK_ESCAPE);
	wait_idle(pi.hProcess);
	/* Preload <p...> commits before the loop so PostMessageW(MSG_IME_COMMIT)
	 * runs with no file I/O between it and a preceding <kXX> WM_KEYDOWN. */
	{
		const char *s = specbuf;
		int preloaded = 0;
		while ((s = strstr(s, "<p")) != NULL)
		{
			const char *e = strchr(s, '>');
			if (e != NULL && (size_t)(e - s - 2) < 160)
			{
				char hex[160];
				size_t l = (size_t)(e - s - 2);
				memcpy(hex, s + 2, l);
				hex[l] = '\0';
				if (add_ime_commit(hex) < 0)
				{
					fprintf(stderr, "cannot preload <p%s>\n", hex);
					TerminateProcess(pi.hProcess, 1);
					return 2;
				}
				preloaded++;
			}
			s = (e != NULL) ? e + 1 : s + 2;
		}
		if (preloaded > 0)
		{
			GetWindowThreadProcessId(hwnd, &ime_pid);
			if (!write_ime_file() || !install_ime_hook())
			{
				fprintf(stderr, "cannot install ime hook\n");
				TerminateProcess(pi.hProcess, 1);
				return 2;
			}
		}
	}
	int p_index = 0;

	spec = specbuf;
	while (*spec)
	{
		if (*spec == '<')
		{
			const char *e = strchr(spec, '>');
			if (e != NULL)
			{
				size_t	l = e - spec - 1;
				char	nm[160];

				if (l < sizeof(nm))
				{
					memcpy(nm, spec + 1, l);
					nm[l] = '\0';
					if (!strcmp(nm, "L")) spec_key(VK_LEFT);
					else if (!strcmp(nm, "R")) spec_key(VK_RIGHT);
					else if (!strcmp(nm, "U")) spec_key(VK_UP);
					else if (!strcmp(nm, "D")) spec_key(VK_DOWN);
					else if (!strcmp(nm, "PGUP")) spec_key(VK_PRIOR);
					else if (!strcmp(nm, "PGDN")) spec_key(VK_NEXT);
					else if (nm[0] == 'u')
					{	/* one UTF-16 unit, as the Unicode window gets it */
						PostMessageW(hwnd, WM_CHAR,
									(WPARAM)strtol(nm + 1, NULL, 16), 1);
						Sleep(15);
					}
					else if (nm[0] == 'e')
					{	/* same, no sleep: an IME commits a whole string in a
						 * burst, faster than the editor can read it */
						PostMessageW(hwnd, WM_CHAR,
									(WPARAM)strtol(nm + 1, NULL, 16), 1);
					}
					else if (nm[0] == 'm')
					{	/* the message a commit really arrives as, no sleep */
						PostMessageW(hwnd, WM_IME_CHAR,
									(WPARAM)strtol(nm + 1, NULL, 16), 1);
					}
					else if (nm[0] == 'c')
					{	/* a real IMM composition commit, as UTF-16 units */
						if (ime_commit(nm + 1) < 0)
						{
							fprintf(stderr, "cannot commit <%s>\n", nm);
							remove_ime_hook();
							return 2;
						}
					}
					else if (nm[0] == 'p')
					{	/* preloaded IMM commit posted back-to-back with no I/O */
						PostMessageW(hwnd, MSG_IME_COMMIT, 0, p_index++);
					}
					else if (nm[0] == 'k')
					{	/* WM_KEYDOWN/WM_KEYUP by virtual-key hex, no sleep */
						WORD	vk = (WORD)strtol(nm + 1, NULL, 16);
						UINT	scan = MapVirtualKey(vk, 0);

						PostMessageW(hwnd, WM_KEYDOWN, vk, (LPARAM)((scan << 16) | 1));
						PostMessageW(hwnd, WM_KEYUP, vk, (LPARAM)((scan << 16) | 0xC0000001));
					}
					else if (!strcmp(nm, "CR")) text_key('\r');
					else if (!strcmp(nm, "ESC")) spec_key(VK_ESCAPE);
					else { fprintf(stderr, "unknown key <%s>\n", nm); return 2; }
					spec = e + 1;
					continue;
				}
			}
		}
		text_key((unsigned char)*spec);
		spec++;
	}

	if (shot != NULL)
	{
		Sleep(1200);				/* let it finish drawing */
		shoot(hwnd, shot);
		TerminateProcess(pi.hProcess, 0);
	}
	WaitForSingleObject(pi.hProcess, 15000);
	GetExitCodeProcess(pi.hProcess, &code);
	if (code == STILL_ACTIVE)
	{
		fprintf(stderr, "editor still running, killing\n");
		TerminateProcess(pi.hProcess, 1);
		code = 99;
	}
	remove_ime_hook();
	return (int)code;
}
