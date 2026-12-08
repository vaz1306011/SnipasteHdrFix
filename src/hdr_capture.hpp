#pragma once
#include <Windows.h>

namespace hdrfix
{
	using BitBltFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, DWORD);

	struct Config
	{
		bool enabled = true;
		bool log = false;
		float knee = 1.0f;   // 1.0 = SDR content bit-exact, HDR highlights clipped hue-preserving
		float desat = 0.15f;
	};

	extern Config g_cfg;

	void load_config(HMODULE self);
	void log(const char* fmt, ...);

	// After the native BitBlt has filled `dst`, redraw every part of the source
	// rectangle that lies on an HDR monitor with a correctly tone-mapped capture.
	// (sx, sy) are virtual-screen coordinates.
	void overlay_hdr(HDC dst, int dx, int dy, int cx, int cy, int sx, int sy, BitBltFn blit);
}
