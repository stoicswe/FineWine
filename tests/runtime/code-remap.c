/* x64 code can live in private memory or a mapped data section, with no PE header.
 * Reuse the same address without flushing, and check that ordinary protection faults
 * still reach the program. Nothing in this test depends on a game or its loader. */
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <stdio.h>

#define SIZE 0x10000
#define REPLACEMENT_SIZE (145u * 1024 * 1024)
#define CHECK(expr) do { if (!(expr)) { printf("code-remap: line %d: %s (error %lu)\n", \
    __LINE__, #expr, GetLastError()); return 1; } } while (0)

typedef unsigned (*function)(void);
typedef void *(WINAPI *alloc2_fn)(HANDLE, void *, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);
static BYTE *base;
static volatile LONG faults;
static volatile ULONG_PTR expected, address;

static LONG CALLBACK handler(EXCEPTION_POINTERS *ep)
{
    EXCEPTION_RECORD *r = ep->ExceptionRecord;
    DWORD old;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2 ||
        r->ExceptionInformation[0] != expected || r->ExceptionInformation[1] != address || faults++)
        return EXCEPTION_CONTINUE_SEARCH;
    if (!VirtualProtect((void *)address, 0x1000, PAGE_EXECUTE_READWRITE, &old))
        return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static unsigned run(BYTE *code, unsigned value)
{
    function volatile fn = (function)code;
    code[0] = 0xb8; /* mov eax, immediate; ret */
    memcpy(code + 1, &value, sizeof(value));
    code[5] = 0xc3;
    return fn();
}

int main(void)
{
    HANDLE process = GetCurrentProcess();
    alloc2_fn alloc2 = (alloc2_fn)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "VirtualAlloc2");
    MEMORY_BASIC_INFORMATION info;
    DWORD old;
    function volatile fn;
    CHECK(alloc2);
    CHECK(AddVectoredExceptionHandler(1, handler));
    /* Touch only three pages of the large replacement. A truncated range or stale
     * translation at either end must fail even if the entry point still works. */
    base = alloc2(process, NULL, REPLACEMENT_SIZE, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, NULL, 0);
    CHECK(base);
    for (unsigned i = 1; i <= 3; i++)
    {
        CHECK(alloc2(process, base, REPLACEMENT_SIZE, MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER,
                     PAGE_EXECUTE_READWRITE, NULL, 0) == base);
        CHECK(run(base, i) == i);
        CHECK(run(base + REPLACEMENT_SIZE / 2, i + 100) == i + 100);
        CHECK(run(base + REPLACEMENT_SIZE - 0x1000, i + 200) == i + 200);
        CHECK(VirtualQuery(base, &info, sizeof(info)) && info.Protect == PAGE_EXECUTE_READWRITE);
        CHECK(VirtualProtect(base + 0x1000, 0x1000, PAGE_NOACCESS, &old));
        CHECK(run(base, i + 10) == i + 10);
        address = (ULONG_PTR)base + 0x1000;
        expected = EXCEPTION_READ_FAULT;
        faults = 0;
        CHECK(*(volatile BYTE *)address == 0 && faults == 1);
        CHECK(VirtualFree(base, REPLACEMENT_SIZE, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER));
    }
    CHECK(VirtualFree(base, 0, MEM_RELEASE));

    for (unsigned i = 1; i <= 3; i++)
    {
        HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE, 0, SIZE, NULL);
        CHECK(section);
        CHECK(MapViewOfFileEx(section, FILE_MAP_WRITE | FILE_MAP_EXECUTE, 0, 0, SIZE, base) == base);
        CHECK(run(base, 20 + i) == 20 + i);
        CHECK(UnmapViewOfFile(base));
        CloseHandle(section);
    }

    CHECK(VirtualAlloc(base, SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE) == base);
    CHECK(run(base, 42) == 42);
    fn = (function)base;
    CHECK(VirtualProtect(base, SIZE, PAGE_EXECUTE_READ, &old));
    CHECK(fn() == 42);
    expected = EXCEPTION_WRITE_FAULT;
    address = (ULONG_PTR)base + 1;
    faults = 0;
    *(volatile BYTE *)address = 43;
    CHECK(faults == 1 && fn() == 43);
    expected = EXCEPTION_EXECUTE_FAULT;
    address = (ULONG_PTR)base;
    CHECK(VirtualProtect(base, SIZE, PAGE_READWRITE, &old));
    faults = 0;
    CHECK(fn() == 43 && faults == 1);
    CHECK(VirtualProtect(base, SIZE, PAGE_NOACCESS, &old));
    faults = 0;
    CHECK(fn() == 43 && faults == 1);
    CHECK(VirtualFree(base, 0, MEM_RELEASE));
    puts("code-remap: ok");
    return 0;
}
