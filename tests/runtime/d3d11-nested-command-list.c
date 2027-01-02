/* A deferred context may execute another command list. "clear" takes "direct" (the inner list on the
 * immediate context, the control) or "nested" (through a second deferred context). "state" checks
 * what the nested list must carry with it: its occlusion, event and staging writes, the dynamic
 * buffer it renames and the restored state; "split" runs the same without nesting, as the control.
 * "append" adds to a dynamic buffer with UpdateSubresource1 after a nested list has renamed it.
 * https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-executecommandlist */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { \
  printf("d3d11-nested-command-list: FAIL " #call " 0x%08lx\n", (unsigned long)hr_); return 1; } } while (0)
#define EXPECT(what, got, want) do { unsigned long got_ = (got), want_ = (want); if (got_ != want_) { \
  printf("d3d11-nested-command-list: FAIL %s is 0x%lx, expected 0x%lx\n", what, got_, want_); return 1; } } while (0)

static ID3D11Device *device;
static ID3D11DeviceContext *ctx;
static ID3D11RenderTargetView *view;
static ID3D11VertexShader *vs;
static ID3D11PixelShader *ps;

static void bind_pipeline(ID3D11DeviceContext *c) {
  D3D11_VIEWPORT viewport = { 0, 0, 4, 4, 0, 1 };
  ID3D11DeviceContext_OMSetRenderTargets(c, 1, &view, NULL);
  ID3D11DeviceContext_RSSetViewports(c, 1, &viewport);
  ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(c, vs, NULL, 0);
  ID3D11DeviceContext_PSSetShader(c, ps, NULL, 0);
}

static void draw(ID3D11DeviceContext *c, ID3D11Query *query, int times) {
  ID3D11DeviceContext_Begin(c, (ID3D11Asynchronous *)query);
  while (times--) ID3D11DeviceContext_Draw(c, 3, 0);
  ID3D11DeviceContext_End(c, (ID3D11Asynchronous *)query);
}

static void fill(ID3D11DeviceContext *c, ID3D11Buffer *buffer, int byte) {
  D3D11_MAPPED_SUBRESOURCE map = {0};
  if (FAILED(ID3D11DeviceContext_Map(c, (ID3D11Resource *)buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
  memset(map.pData, byte, 256);
  ID3D11DeviceContext_Unmap(c, (ID3D11Resource *)buffer, 0);
}

static DWORD first_word(ID3D11Resource *resource) {
  D3D11_MAPPED_SUBRESOURCE map = {0};
  DWORD word;
  if (FAILED(ID3D11DeviceContext_Map(ctx, resource, 0, D3D11_MAP_READ, 0, &map))) return 0xdeaddead;
  word = *(DWORD *)map.pData;
  ID3D11DeviceContext_Unmap(ctx, resource, 0);
  return word;
}

static unsigned long result(ID3D11Query *query, UINT size) {
  UINT64 data = 0;
  for (int i = 0; i < 5000; i++) {
    if (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)query, &data, size, 0) == S_OK) return data;
    Sleep(1);
  }
  return 0xdeaddead;
}

static int compile(const char *source, const char *profile, ID3DBlob **blob) {
  CHECK(D3DCompile(source, strlen(source), NULL, NULL, NULL, "main", profile, 0, 0, blob, NULL));
  return 0;
}

static int state(int nest) {
  static unsigned char bytes[256];
  ID3D11DeviceContext *inner, *outer;
  ID3D11CommandList *inner_list, *first_list, *second_list = NULL;
  ID3D11Buffer *dynamic, *seen_before, *seen_inside, *seen_after, *written;
  ID3D11Query *before, *inside, *after, *event;
  ID3D11RenderTargetView *bound = NULL;
  ID3D11DeviceContext *c;
  D3D11_BUFFER_DESC desc = { 256, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
  D3D11_BUFFER_DESC read = { 256, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
  ID3D11Buffer *source;
  D3D11_BUFFER_DESC from = { 256, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
  D3D11_SUBRESOURCE_DATA initial = { bytes, 0, 0 };
  D3D11_QUERY_DESC occlusion = { D3D11_QUERY_OCCLUSION, 0 }, done = { D3D11_QUERY_EVENT, 0 };

  CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &dynamic));
  CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &seen_before));
  CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &seen_inside));
  CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &seen_after));
  CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &written));
  memset(bytes, 0x44, sizeof(bytes));
  CHECK(ID3D11Device_CreateBuffer(device, &from, &initial, &source));
  CHECK(ID3D11Device_CreateQuery(device, &occlusion, &before));
  CHECK(ID3D11Device_CreateQuery(device, &occlusion, &inside));
  CHECK(ID3D11Device_CreateQuery(device, &occlusion, &after));
  CHECK(ID3D11Device_CreateQuery(device, &done, &event));
  CHECK(ID3D11Device_CreateDeferredContext(device, 0, &inner));
  CHECK(ID3D11Device_CreateDeferredContext(device, 0, &outer));

  /* the nested list: one draw counted twice over, a renamed buffer, a staging write and an event */
  bind_pipeline(inner);
  draw(inner, inside, 2);
  fill(inner, dynamic, 0x22);
  ID3D11DeviceContext_CopyResource(inner, (ID3D11Resource *)seen_inside, (ID3D11Resource *)dynamic);
  ID3D11DeviceContext_CopyResource(inner, (ID3D11Resource *)written, (ID3D11Resource *)source);
  ID3D11DeviceContext_End(inner, (ID3D11Asynchronous *)event);
  CHECK(ID3D11DeviceContext_FinishCommandList(inner, FALSE, &inner_list));

  c = outer;
  bind_pipeline(c);
  draw(c, before, 1);
  fill(c, dynamic, 0x11);
  ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)seen_before, (ID3D11Resource *)dynamic);
  if (nest) {
    ID3D11DeviceContext_ExecuteCommandList(c, inner_list, TRUE);
  } else {
    CHECK(ID3D11DeviceContext_FinishCommandList(c, TRUE, &first_list));
    ID3D11DeviceContext_ExecuteCommandList(ctx, first_list, FALSE);
    ID3D11DeviceContext_ExecuteCommandList(ctx, inner_list, FALSE);
  }
  ID3D11DeviceContext_OMGetRenderTargets(c, 1, &bound, NULL);
  EXPECT("restored render target", bound == view, 1);
  /* drawing with the restored state */
  draw(c, after, 3);
  ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)seen_after, (ID3D11Resource *)dynamic);
  CHECK(ID3D11DeviceContext_FinishCommandList(c, FALSE, &second_list));
  /* the outer list alone keeps the nested one alive */
  ID3D11CommandList_Release(inner_list);

  for (int run = 0; run < (nest ? 3 : 1); run++) {
    ID3D11DeviceContext_ExecuteCommandList(ctx, second_list, FALSE);
    EXPECT("query before", result(before, 8), 16);
    EXPECT("query inside", result(inside, 8), 32);
    EXPECT("query after", result(after, 8), 48);
    EXPECT("event", result(event, 4) != 0xdeaddead, 1);
    EXPECT("buffer before", first_word((ID3D11Resource *)seen_before), 0x11111111);
    EXPECT("buffer inside", first_word((ID3D11Resource *)seen_inside), 0x22222222);
    EXPECT("buffer after", first_word((ID3D11Resource *)seen_after), 0x22222222);
    EXPECT("staging write", first_word((ID3D11Resource *)written), 0x44444444);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)seen_after, (ID3D11Resource *)dynamic);
    EXPECT("buffer left behind", first_word((ID3D11Resource *)seen_after), 0x22222222);
  }
  ID3D11CommandList_Release(second_list);

  /* without restoring, the state is the default one afterwards */
  ID3D11DeviceContext_ClearState(inner);
  CHECK(ID3D11DeviceContext_FinishCommandList(inner, FALSE, &inner_list));
  bind_pipeline(outer);
  ID3D11DeviceContext_ExecuteCommandList(outer, inner_list, FALSE);
  ID3D11DeviceContext_OMGetRenderTargets(outer, 1, &bound, NULL);
  EXPECT("default render target", bound == NULL, 1);
  return 0;
}

static int append(void) {
  ID3D11DeviceContext *inner, *outer;
  ID3D11DeviceContext1 *outer1;
  ID3D11CommandList *inner_list, *outer_list;
  ID3D11Buffer *dynamic, *seen;
  D3D11_BUFFER_DESC desc = { 256, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
  D3D11_BUFFER_DESC read = { 256, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
  D3D11_BOX box = { 0, 0, 0, 4, 1, 1 };
  D3D11_MAPPED_SUBRESOURCE map = {0};
  const DWORD added = 0x33333333;

  CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &dynamic));
  CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &seen));
  CHECK(ID3D11Device_CreateDeferredContext(device, 0, &inner));
  CHECK(ID3D11Device_CreateDeferredContext(device, 0, &outer));
  CHECK(ID3D11DeviceContext_QueryInterface(outer, &IID_ID3D11DeviceContext1, (void **)&outer1));

  fill(inner, dynamic, 0x22);
  CHECK(ID3D11DeviceContext_FinishCommandList(inner, FALSE, &inner_list));

  fill(outer, dynamic, 0x11);
  ID3D11DeviceContext_ExecuteCommandList(outer, inner_list, FALSE);
  printf("d3d11-nested-command-list: appending\n");
  ID3D11DeviceContext1_UpdateSubresource1(outer1, (ID3D11Resource *)dynamic, 0, &box, &added, 0, 0,
                                          D3D11_COPY_NO_OVERWRITE);
  CHECK(ID3D11DeviceContext_FinishCommandList(outer, FALSE, &outer_list));
  ID3D11DeviceContext_ExecuteCommandList(ctx, outer_list, FALSE);

  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)seen, (ID3D11Resource *)dynamic);
  CHECK(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)seen, 0, D3D11_MAP_READ, 0, &map));
  EXPECT("appended word", ((DWORD *)map.pData)[0], 0x33333333);
  EXPECT("word the nested list left", ((DWORD *)map.pData)[1], 0x22222222);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)seen, 0);
  return 0;
}

int main(int argc, char **argv) {
  ID3D11Texture2D *target, *staging;
  const float green[4] = {0, 1, 0, 1};
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc != 2) return 2;
  CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &ctx));

  D3D11_TEXTURE2D_DESC desc = { 4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                                D3D11_BIND_RENDER_TARGET, 0, 0 };
  CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &target));
  CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view));
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging));

  if (!strcmp(argv[1], "append")) {
    if (append()) return 1;
  } else if (!strcmp(argv[1], "state") || !strcmp(argv[1], "split")) {
    ID3DBlob *vs_blob, *ps_blob;
    if (compile("float4 main(uint i : SV_VertexID) : SV_Position"
                " { return float4((i & 2) * 2.0 - 1, (i & 1) * 4.0 - 1, 0.5, 1); }", "vs_5_0", &vs_blob) ||
        compile("float4 main() : SV_Target { return float4(0, 1, 0, 1); }", "ps_5_0", &ps_blob)) return 1;
    CHECK(ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(vs_blob),
                                          ID3D10Blob_GetBufferSize(vs_blob), NULL, &vs));
    CHECK(ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(ps_blob),
                                         ID3D10Blob_GetBufferSize(ps_blob), NULL, &ps));
    printf("d3d11-nested-command-list: nesting\n");
    if (state(!strcmp(argv[1], "state"))) return 1;
  } else {
    ID3D11DeviceContext *inner, *outer;
    ID3D11CommandList *inner_list, *outer_list;
    if (strcmp(argv[1], "direct") && strcmp(argv[1], "nested")) return 2;
    CHECK(ID3D11Device_CreateDeferredContext(device, 0, &inner));
    ID3D11DeviceContext_ClearRenderTargetView(inner, view, green);
    CHECK(ID3D11DeviceContext_FinishCommandList(inner, FALSE, &inner_list));

    if (!strcmp(argv[1], "nested")) {
      CHECK(ID3D11Device_CreateDeferredContext(device, 0, &outer));
      printf("d3d11-nested-command-list: nesting\n");
      ID3D11DeviceContext_ExecuteCommandList(outer, inner_list, FALSE);
      CHECK(ID3D11DeviceContext_FinishCommandList(outer, FALSE, &outer_list));
      ID3D11DeviceContext_ExecuteCommandList(ctx, outer_list, FALSE);
    } else {
      ID3D11DeviceContext_ExecuteCommandList(ctx, inner_list, FALSE);
    }

    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)target);
    EXPECT("pixel", first_word((ID3D11Resource *)staging), 0xff00ff00);
  }
  printf("d3d11-nested-command-list: ok\n");
  return 0;
}
