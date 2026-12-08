// Verifies the fix: shows a window with known sRGB values on an HDR monitor,
// captures it with BitBlt before and after loading version.dll, and compares
// the captures against the exact values that were drawn.
//
// usage: hdrtest.exe <path to version.dll> [output dir]

#include <Windows.h>
#include <dxgi1_6.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
	constexpr int W = 512, BAND = 64, BANDS = 5, H = BAND * BANDS;
	std::vector<uint32_t> g_pattern; // BGRA, top-down

	uint32_t bgra(int r, int g, int b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }

	void make_pattern()
	{
		g_pattern.resize(W * H);
		for (int y = 0; y < H; ++y)
			for (int x = 0; x < W; ++x)
			{
				int v = x / 2;
				uint32_t c = 0;
				switch (y / BAND)
				{
				case 0: c = bgra(v, v, v); break;
				case 1: c = bgra(v, 0, 0); break;
				case 2: c = bgra(0, v, 0); break;
				case 3: c = bgra(0, 0, v); break;
				case 4: c = bgra(v, 255 - v, (v * 7) & 255); break;
				}
				g_pattern[y * W + x] = c;
			}
	}

	LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
	{
		if (m == WM_PAINT)
		{
			PAINTSTRUCT ps;
			HDC dc = BeginPaint(h, &ps);
			BITMAPINFO bi{};
			bi.bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB };
			SetDIBitsToDevice(dc, 0, 0, W, H, 0, 0, 0, H, g_pattern.data(), &bi, DIB_RGB_COLORS);
			EndPaint(h, &ps);
			return 0;
		}
		return DefWindowProcW(h, m, w, l);
	}

	void pump(int ms)
	{
		auto end = GetTickCount64() + ms;
		while (GetTickCount64() < end)
		{
			MSG msg;
			while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
			Sleep(10);
		}
	}

	std::vector<uint32_t> capture(int x, int y, int w, int h, double* ms = nullptr)
	{
		std::vector<uint32_t> out(static_cast<size_t>(w) * h);
		BITMAPINFO bi{};
		bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
		void* bits;
		HDC screen = GetDC(nullptr);
		HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
		HDC mem = CreateCompatibleDC(screen);
		auto old = SelectObject(mem, bmp);
		auto t0 = std::chrono::steady_clock::now();
		BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT);
		GdiFlush();
		auto t1 = std::chrono::steady_clock::now();
		if (ms)
			*ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
		memcpy(out.data(), bits, out.size() * 4);
		SelectObject(mem, old);
		DeleteDC(mem);
		DeleteObject(bmp);
		ReleaseDC(nullptr, screen);
		return out;
	}

	void save_bmp(const std::wstring& path, const std::vector<uint32_t>& px, int w, int h)
	{
		BITMAPFILEHEADER fh{};
		BITMAPINFOHEADER ih{ sizeof(ih), w, -h, 1, 32, BI_RGB };
		fh.bfType = 0x4D42;
		fh.bfOffBits = sizeof(fh) + sizeof(ih);
		fh.bfSize = fh.bfOffBits + static_cast<DWORD>(px.size() * 4);
		FILE* f = nullptr;
		if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f)
			return;
		fwrite(&fh, sizeof(fh), 1, f);
		fwrite(&ih, sizeof(ih), 1, f);
		fwrite(px.data(), 4, px.size(), f);
		fclose(f);
	}

	bool compare(const char* label, const std::vector<uint32_t>& got)
	{
		static const char* bands[] = { "gray", "red", "green", "blue", "mixed" };
		bool all_exact = true;
		printf("  %s\n", label);
		for (int b = 0; b < BANDS; ++b)
		{
			int max_d = 0, exact = 0, n = 0;
			double sum = 0;
			int worst_x = 0;
			for (int y = b * BAND; y < (b + 1) * BAND; ++y)
				for (int x = 0; x < W; ++x)
				{
					uint32_t e = g_pattern[y * W + x], g = got[y * W + x];
					int d = 0;
					for (int s = 0; s < 24; s += 8)
						d = max(d, abs(int((e >> s) & 255) - int((g >> s) & 255)));
					if (d > max_d) max_d = d, worst_x = x;
					exact += d == 0;
					sum += d;
					++n;
				}
			if (exact != n)
				all_exact = false;
			uint32_t e = g_pattern[b * BAND * W + worst_x], g = got[b * BAND * W + worst_x];
			printf("    %-5s exact %6.2f%%  max diff %3d  mean diff %6.3f  (worst: expected %06X got %06X)\n",
				   bands[b], 100.0 * exact / n, max_d, sum / n, e & 0xFFFFFF, g & 0xFFFFFF);
		}
		return all_exact;
	}
}

int wmain(int argc, wchar_t** argv)
{
	if (argc < 2)
	{
		printf("usage: hdrtest <version.dll> [outdir]\n");
		return 2;
	}
	std::wstring outdir = argc > 2 ? argv[2] : L".";
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	// list outputs, pick an HDR one
	ComPtr<IDXGIFactory1> factory;
	CreateDXGIFactory1(IID_PPV_ARGS(&factory));
	RECT target{};
	bool found_hdr = false;
	ComPtr<IDXGIAdapter1> ad;
	for (UINT i = 0; factory->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i, ad.Reset())
	{
		DXGI_ADAPTER_DESC1 add;
		ad->GetDesc1(&add);
		ComPtr<IDXGIOutput> o;
		for (UINT j = 0; ad->EnumOutputs(j, &o) != DXGI_ERROR_NOT_FOUND; ++j, o.Reset())
		{
			ComPtr<IDXGIOutput6> o6;
			o.As(&o6);
			DXGI_OUTPUT_DESC1 d;
			o6->GetDesc1(&d);
			bool hdr = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
			printf("output %ls on %ls: (%ld,%ld)-(%ld,%ld) rot=%d %s\n", d.DeviceName, add.Description,
				   d.DesktopCoordinates.left, d.DesktopCoordinates.top, d.DesktopCoordinates.right, d.DesktopCoordinates.bottom,
				   d.Rotation, hdr ? "HDR" : "SDR");
			if (hdr && !found_hdr)
				target = d.DesktopCoordinates, found_hdr = true;
		}
	}
	if (!found_hdr)
	{
		printf("no HDR monitor active - nothing to verify\n");
		return 3;
	}

	make_pattern();
	WNDCLASSW wc{};
	wc.lpfnWndProc = wndproc;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"hdrtest";
	RegisterClassW(&wc);
	const int wx = target.left + 100, wy = target.top + 100;
	HWND wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"hdrtest", L"hdrtest", WS_POPUP,
							   wx, wy, W, H, nullptr, nullptr, wc.hInstance, nullptr);
	ShowWindow(wnd, SW_SHOWNOACTIVATE);
	UpdateWindow(wnd);
	pump(1500);
	DwmFlush();
	DwmFlush();

	double ms;
	auto native = capture(wx, wy, W, H, &ms);
	printf("\nnative BitBlt (%.1f ms):\n", ms);
	compare("before fix", native);
	save_bmp(outdir + L"\\native.bmp", native, W, H);

	{
		int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
		int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
		save_bmp(outdir + L"\\full_native.bmp", capture(vx, vy, vw, vh), vw, vh);
	}

	HMODULE mod = LoadLibraryW(argv[1]);
	if (!mod)
	{
		printf("LoadLibrary failed: %lu\n", GetLastError());
		return 1;
	}
	// proxy exports must still work
	DWORD dummy;
	DWORD sz = GetFileVersionInfoSizeW(L"C:\\Windows\\System32\\notepad.exe", &dummy);
	auto pfn = GetProcAddress(mod, "GetFileVersionInfoSizeW");
	printf("\nproxy: GetProcAddress(GetFileVersionInfoSizeW)=%p, size via proxy=%lu, direct=%lu\n", (void*)pfn,
		   pfn ? reinterpret_cast<DWORD(WINAPI*)(LPCWSTR, LPDWORD)>(pfn)(L"C:\\Windows\\System32\\notepad.exe", &dummy) : 0, sz);

	bool ok = true;
	auto fixed = capture(wx, wy, W, H, &ms);
	printf("\nhooked BitBlt, cold (%.1f ms):\n", ms);
	ok &= compare("after fix", fixed);
	save_bmp(outdir + L"\\fixed.bmp", fixed, W, H);

	pump(300);
	fixed = capture(wx, wy, W, H, &ms);
	printf("\nhooked BitBlt, warm / static screen (%.1f ms):\n", ms);
	ok &= compare("after fix", fixed);

	pump(4500); // let the idle timer release the duplication
	fixed = capture(wx, wy, W, H, &ms);
	save_bmp(outdir + L"\\fixed_idle.bmp", fixed, W, H);
	printf("\nhooked BitBlt, after idle release (%.1f ms):\n", ms);
	ok &= compare("after fix", fixed);

	// partial region straddling the window edge (offset handling)
	{
		const int ox = 37, oy = 21, cw = 200, ch = 100;
		auto part = capture(wx + ox, wy + oy, cw, ch);
		int bad = 0;
		for (int y = 0; y < ch; ++y)
			for (int x = 0; x < cw; ++x)
				bad += (part[y * cw + x] & 0xFFFFFF) != (g_pattern[(y + oy) * W + (x + ox)] & 0xFFFFFF);
		printf("\npartial region offset test: %d mismatching pixels\n", bad);
		ok &= bad == 0;
	}

	DestroyWindow(wnd);

	// whole virtual desktop smoke test
	int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
	int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
	auto full = capture(vx, vy, vw, vh, &ms);
	printf("full virtual desktop %dx%d captured in %.1f ms\n", vw, vh, ms);
	save_bmp(outdir + L"\\full.bmp", full, vw, vh);

	printf("\nRESULT: %s\n", ok ? "PASS (bit-exact)" : "FAIL");
	return ok ? 0 : 1;
}
