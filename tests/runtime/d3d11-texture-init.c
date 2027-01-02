/* d3d11-texture-init.c: creates enough textures to fill DXMT's resource initializer several times
 * over and reads every one back. DXMT batches the upload (or zero fill) of new textures; when a
 * batch is full it must be sent and the texture that did not fit must still be filled. Built for
 * ARM64 and for x64 by scripts/test-finewine-runtime.sh. Prints "d3d11-texture-init: ok". */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>

#define SIDE 16
#define COUNT 20000

static ID3D11Device *device;
static ID3D11DeviceContext *ctx;

static void die(const char *what)
{
    printf("d3d11-texture-init: FAILED (%s)\n", what);
    exit(1);
}

static ID3D11Texture2D *texture(UINT side, DXGI_FORMAT format, UINT bind, const D3D11_SUBRESOURCE_DATA *data)
{
    D3D11_TEXTURE2D_DESC d = {side, side, 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0};
    ID3D11Texture2D *t;
    if (!bind) { d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; }
    if (FAILED(ID3D11Device_CreateTexture2D(device, &d, data, &t))) die("CreateTexture2D");
    return t;
}

/* Number of 32-bit pixels of `source` that differ from `expected`. */
static unsigned long differing(ID3D11Texture2D *source, ID3D11Texture2D *staging, UINT side, unsigned expected)
{
    D3D11_MAPPED_SUBRESOURCE map;
    unsigned long count = 0;
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)source);
    if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map))) die("Map");
    for (UINT y = 0; y < side; y++) {
        const unsigned *row = (const unsigned *)((const char *)map.pData + y * map.RowPitch);
        for (UINT x = 0; x < side; x++) count += row[x] != expected;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    return count;
}

/* Textures with initial data, each with its own value. Returns how many lost it. */
static int uploads(DXGI_FORMAT format, UINT bind, unsigned base)
{
    static ID3D11Texture2D *made[COUNT];
    unsigned pixels[SIDE * SIDE];
    D3D11_SUBRESOURCE_DATA data = {pixels, SIDE * 4, 0};
    ID3D11Texture2D *staging = texture(SIDE, format, 0, NULL);
    int wrong = 0;
    for (int i = 0; i < COUNT; i++) {
        for (int p = 0; p < SIDE * SIDE; p++) pixels[p] = base + (unsigned)i;
        made[i] = texture(SIDE, format, bind, &data);
    }
    for (int i = 0; i < COUNT; i++) {
        wrong += differing(made[i], staging, SIDE, base + (unsigned)i) != 0;
        ID3D11Texture2D_Release(made[i]);
    }
    ID3D11Texture2D_Release(staging);
    return wrong;
}

int main(void)
{
    /* Growing sizes: each makes DXMT replace the zero-filled buffer it copies from. */
    static const UINT sizes[] = {64, 256, 1024, 4096};
    int colour, depth, zero = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                 &device, NULL, &ctx)))
        die("D3D11CreateDevice");

    for (int i = 0; i < 4; i++) {
        ID3D11Texture2D *t = texture(sizes[i], DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, NULL);
        ID3D11Texture2D *staging = texture(sizes[i], DXGI_FORMAT_B8G8R8A8_UNORM, 0, NULL);
        unsigned long dirty = differing(t, staging, sizes[i], 0);
        if (dirty) { printf("size %u without initial data: %lu pixels not zero\n", sizes[i], dirty); zero++; }
        ID3D11Texture2D_Release(staging);
        ID3D11Texture2D_Release(t);
    }

    colour = uploads(DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, 0x80000000u);
    printf("colour textures that lost their data: %d of %d\n", colour, COUNT);
    /* Depth and stencil go up as two copies, so a full batch can also fall between them. */
    depth = uploads(DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL, 0x01000000u);
    printf("depth textures that lost their data: %d of %d\n", depth, COUNT);

    if (zero || colour || depth) die("wrong texture contents");
    printf("d3d11-texture-init: ok\n");
    return 0;
}
