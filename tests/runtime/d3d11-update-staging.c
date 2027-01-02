/* UpdateSubresource may write a STAGING resource (only IMMUTABLE, DYNAMIC, depth-stencil and
 * multisampled ones are excluded). Takes "buffer" or "texture", and "deferred" to record the update
 * in a command list. Writes the whole resource, then a box of it, and compares every byte.
 * https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-updatesubresource */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>

#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { \
  printf("d3d11-update-staging: FAIL " #call " 0x%08lx\n", (unsigned long)hr_); return 1; } } while (0)

static ID3D11Device *device;
static ID3D11DeviceContext *ctx, *deferred;

/* Rows and offsets are counted in blocks: a texel, or 4x4 texels for BC1. */
struct layout { const char *name; UINT columns, rows, slices, unit, subresource; D3D11_BOX box; UINT block; };

static int check(const struct layout *t, ID3D11Resource *resource) {
  static unsigned char first[4096], second[4096], expected[4096];
  ID3D11DeviceContext *writer = deferred ? deferred : ctx;
  D3D11_MAPPED_SUBRESOURCE map = {0};
  /* Source rows are padded, so that a pitch taken from the wrong side shows. */
  UINT pitch = t->columns * t->unit + 12, depth = pitch * t->rows;
  UINT left = t->box.left / t->block, top = t->box.top / t->block;
  UINT width = (t->box.right - t->box.left) / t->block, height = (t->box.bottom - t->box.top) / t->block;

  for (UINT i = 0; i < sizeof(first); i++) { first[i] = i % 251; second[i] = 255 - i % 241; }
  ID3D11DeviceContext_UpdateSubresource(writer, resource, t->subresource, NULL, first, pitch, depth);
  ID3D11DeviceContext_UpdateSubresource(writer, resource, t->subresource, &t->box, second, pitch, depth);
  if (deferred) {
    ID3D11CommandList *list;
    CHECK(ID3D11DeviceContext_FinishCommandList(deferred, FALSE, &list));
    ID3D11DeviceContext_ExecuteCommandList(ctx, list, FALSE);
    ID3D11CommandList_Release(list);
  }

  for (UINT z = 0; z < t->slices; z++)
    for (UINT y = 0; y < t->rows; y++)
      memcpy(expected + (z * t->rows + y) * t->columns * t->unit, first + z * depth + y * pitch, t->columns * t->unit);
  for (UINT z = 0; z < t->box.back - t->box.front; z++)
    for (UINT y = 0; y < height; y++)
      memcpy(expected + (((z + t->box.front) * t->rows + y + top) * t->columns + left) * t->unit,
             second + z * depth + y * pitch, width * t->unit);

  CHECK(ID3D11DeviceContext_Map(ctx, resource, t->subresource, D3D11_MAP_READ, 0, &map));
  for (UINT z = 0; z < t->slices; z++)
    for (UINT y = 0; y < t->rows; y++)
      if (memcmp((char *)map.pData + z * map.DepthPitch + y * map.RowPitch,
                 expected + (z * t->rows + y) * t->columns * t->unit, t->columns * t->unit)) {
        printf("d3d11-update-staging: FAIL %s slice %u row %u reads back wrong\n", t->name, z, y);
        return 1;
      }
  ID3D11DeviceContext_Unmap(ctx, resource, t->subresource);
  return 0;
}

int main(int argc, char **argv) {
  ID3D11Resource *resource;
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc < 2 || (strcmp(argv[1], "buffer") && strcmp(argv[1], "texture"))) return 2;
  CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &ctx));
  if (argc > 2) CHECK(ID3D11Device_CreateDeferredContext(device, 0, &deferred));
  printf("d3d11-update-staging: updating\n");

  if (!strcmp(argv[1], "buffer")) {
    struct layout t = { "buffer", 256, 1, 1, 1, 0, { 20, 0, 0, 57, 1, 1 }, 1 };
    D3D11_BUFFER_DESC desc = { 256, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, (ID3D11Buffer **)&resource));
    if (check(&t, resource)) return 1;
  } else {
    /* mip 1 of slice 1 in an array of two 16x16 textures */
    struct layout array = { "2D array mip", 8, 8, 1, 4, 3, { 1, 2, 0, 6, 7, 1 }, 1 };
    struct layout volume = { "3D", 8, 4, 4, 4, 0, { 2, 1, 1, 7, 3, 3 }, 1 };
    struct layout bc = { "BC1", 4, 4, 1, 8, 0, { 4, 8, 0, 12, 16, 1 }, 4 };
    D3D11_TEXTURE2D_DESC desc = { 16, 16, 2, 2, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_STAGING,
                                  0, D3D11_CPU_ACCESS_READ, 0 };
    D3D11_TEXTURE3D_DESC desc3d = { 8, 4, 4, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_STAGING,
                                    0, D3D11_CPU_ACCESS_READ, 0 };
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, (ID3D11Texture2D **)&resource));
    if (check(&array, resource)) return 1;
    CHECK(ID3D11Device_CreateTexture3D(device, &desc3d, NULL, (ID3D11Texture3D **)&resource));
    if (check(&volume, resource)) return 1;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_BC1_UNORM;
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, (ID3D11Texture2D **)&resource));
    if (check(&bc, resource)) return 1;
  }
  printf("d3d11-update-staging: ok\n");
  return 0;
}
