#include <Windows.h>
#include <MinHook.h>

#include "hdr_capture.hpp"

namespace
{
	hdrfix::BitBltFn g_orig_bitblt = nullptr;
	thread_local bool t_busy = false;

	bool is_screen_dc(HDC dc)
	{
		if (GetObjectType(dc) != OBJ_DC)
			return false; // memory DCs etc.
		HWND wnd = WindowFromDC(dc);
		return wnd == nullptr || wnd == GetDesktopWindow();
	}

	bool caller_is_per_monitor_aware()
	{
		// Only then are BitBlt screen coordinates physical pixels, matching DXGI.
		return GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext()) == DPI_AWARENESS_PER_MONITOR_AWARE;
	}

	BOOL WINAPI bitblt_hook(HDC dst, int x, int y, int cx, int cy, HDC src, int x1, int y1, DWORD rop)
	{
		const BOOL result = g_orig_bitblt(dst, x, y, cx, cy, src, x1, y1, rop);

		if (!result || t_busy || !src || cx <= 0 || cy <= 0 || (rop & ~CAPTUREBLT) != SRCCOPY || !is_screen_dc(src))
			return result;
		if (!caller_is_per_monitor_aware())
			return result;

		t_busy = true;
		try
		{
			// GetDCOrgEx is relative to the top-left of the virtual screen surface
			// (non-zero for GetDC(NULL) when a monitor sits left of / above the primary).
			POINT org{};
			GetDCOrgEx(src, &org);
			const int sx = org.x + GetSystemMetrics(SM_XVIRTUALSCREEN) + x1;
			const int sy = org.y + GetSystemMetrics(SM_YVIRTUALSCREEN) + y1;
			hdrfix::overlay_hdr(dst, x, y, cx, cy, sx, sy, g_orig_bitblt);
		}
		catch (...)
		{
			hdrfix::log("exception in overlay_hdr");
		}
		t_busy = false;

		return result;
	}

	void install_hooks()
	{
		HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
		if (!gdi)
			gdi = LoadLibraryW(L"gdi32.dll");
		void* target = gdi ? reinterpret_cast<void*>(GetProcAddress(gdi, "BitBlt")) : nullptr;
		if (!target)
			return;

		if (MH_Initialize() != MH_OK)
			return;
		if (MH_CreateHook(target, reinterpret_cast<void*>(&bitblt_hook), reinterpret_cast<void**>(&g_orig_bitblt)) != MH_OK)
			return;
		MH_EnableHook(target);
	}
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		DisableThreadLibraryCalls(instance);
		hdrfix::load_config(instance);
		if (hdrfix::g_cfg.enabled)
			install_hooks();
	}
	// No cleanup on detach: D3D objects are deliberately leaked at process exit.
	return TRUE;
}
