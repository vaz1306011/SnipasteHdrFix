// scRGB (FP16, linear BT.709, 1.0 = 80 nits) -> sRGB 8-bit
//
// Windows HDR composes SDR content as: scRGB = sRGB_EOTF(v) * (SDR white / 80 nits).
// Inverting exactly that (divide by white scale, apply piecewise sRGB OETF) makes
// every SDR pixel round-trip bit-exact. Only pixels brighter than SDR white
// (real HDR highlights) are compressed, hue-preserving.

Texture2D<float4> src : register(t0);
RWTexture2D<unorm float4> dst : register(u0);

cbuffer params : register(b0)
{
	int2  origin;      // region top-left, monitor desktop-local (rotated) coords
	uint2 size;        // region size
	uint2 tex_size;    // duplication texture size (panel orientation)
	uint  rotation;    // DXGI_MODE_ROTATION
	float white_scale; // 80 / SDR white nits
	float knee;        // start of highlight roll-off, relative to SDR white (1.0 = SDR exact)
	float desat;       // highlight desaturation strength
	float2 pad;
};

float3 srgb_oetf(float3 c)
{
	float3 lo = c * 12.92;
	float3 hi = 1.055 * pow(max(c, 0.0031308), 1.0 / 2.4) - 0.055;
	return c <= 0.0031308 ? lo : hi;
}

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= size.x || id.y >= size.y)
		return;

	int2 d = origin + int2(id.xy);
	int2 s;
	// mapping from Microsoft's DesktopDuplication sample (desktop coords -> texture coords)
	switch (rotation)
	{
	case 2:  s = int2(d.y, int(tex_size.y) - 1 - d.x); break;                       // ROTATE90
	case 3:  s = int2(int(tex_size.x) - 1 - d.x, int(tex_size.y) - 1 - d.y); break; // ROTATE180
	case 4:  s = int2(int(tex_size.x) - 1 - d.y, d.x); break;                       // ROTATE270
	default: s = d; break;
	}

	float3 c = src.Load(int3(s, 0)).rgb * white_scale;
	c = max(c, 0.0); // drop out-of-BT.709 (negative scRGB) components

	float m = max(c.r, max(c.g, c.b));
	if (m > knee)
	{
		float new_m = knee >= 1.0 ? 1.0 : knee + (1.0 - knee) * (1.0 - exp(-(m - knee) / (1.0 - knee)));
		c *= new_m / m;
		float g = 1.0 - 1.0 / (desat * (m - new_m) + 1.0);
		c = lerp(c, new_m.xxx, g);
	}

	c = saturate(srgb_oetf(c));
	// UAV is R8G8B8A8, but the CPU side wants BGRA (GDI DIB layout)
	dst[id.xy] = float4(c.b, c.g, c.r, 1.0);
}
