/* A driver that reports MapOnDefaultBuffers / MapOnDefaultTextures promises that a DEFAULT
 * resource with CPU access can be mapped (D3D11.3). Takes "buffer" or "texture": uses the
 * promise only when it is made, and reads back what was written.
 * https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_feature_data_d3d11_options2 */
#define COBJMACROS
#include <windows.h>
#include <d3d11_3.h>
#include <stdio.h>
#include <string.h>

#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { \
  printf("d3d11-map-default: FAIL " #call " 0x%08lx\n", (unsigned long)hr_); return 1; } } while (0)

int main(int argc, char **argv) {
  ID3D11Device *device;
  ID3D11DeviceContext *ctx;
  D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc != 2 || (strcmp(argv[1], "buffer") && strcmp(argv[1], "texture"))) return 2;
  CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &ctx));

  if (!strcmp(argv[1], "buffer")) {
    D3D11_FEATURE_DATA_D3D11_OPTIONS1 options = {0};
    CHECK(ID3D11Device_CheckFeatureSupport(device, D3D11_FEATURE_D3D11_OPTIONS1, &options, sizeof(options)));
    if (!options.MapOnDefaultBuffers) { printf("d3d11-map-default: ok (buffers not offered)\n"); return 0; }
    D3D11_BUFFER_DESC desc = { 256, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE,
                               D3D11_CPU_ACCESS_WRITE | D3D11_CPU_ACCESS_READ,
                               D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0 };
    ID3D11Buffer *buffer;
    D3D11_MAPPED_SUBRESOURCE map = {0};
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &buffer));
    CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)buffer, 0, D3D11_MAP_WRITE, 0, &map));
    memset(map.pData, 0x5a, 256);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)buffer, 0);
    CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)buffer, 0, D3D11_MAP_READ, 0, &map));
    if (((unsigned char *)map.pData)[255] != 0x5a) { printf("d3d11-map-default: FAIL buffer reads back wrong\n"); return 1; }
  } else {
    D3D11_FEATURE_DATA_D3D11_OPTIONS2 options = {0};
    CHECK(ID3D11Device_CheckFeatureSupport(device, D3D11_FEATURE_D3D11_OPTIONS2, &options, sizeof(options)));
    if (!options.MapOnDefaultTextures) { printf("d3d11-map-default: ok (textures not offered)\n"); return 0; }
    ID3D11Device3 *device3;
    CHECK(ID3D11Device_QueryInterface(device, &IID_ID3D11Device3, (void **)&device3));
    D3D11_TEXTURE2D_DESC desc = { 4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                                  D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE | D3D11_CPU_ACCESS_READ, 0 };
    ID3D11Texture2D *texture;
    DWORD in[16], out[16] = {0};
    memset(in, 0x5a, sizeof(in));
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &texture));
    CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)texture, 0, D3D11_MAP_WRITE, 0, NULL));
    printf("d3d11-map-default: mapped, writing\n");
    ID3D11Device3_WriteToSubresource(device3, (ID3D11Resource *)texture, 0, NULL, in, 16, 64);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)texture, 0);
    CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)texture, 0, D3D11_MAP_READ, 0, NULL));
    ID3D11Device3_ReadFromSubresource(device3, out, 16, 64, (ID3D11Resource *)texture, 0, NULL);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)texture, 0);
    if (memcmp(in, out, sizeof(in))) { printf("d3d11-map-default: FAIL texture reads back wrong\n"); return 1; }
  }
  printf("d3d11-map-default: ok\n");
  return 0;
}
