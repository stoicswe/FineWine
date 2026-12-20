/* MSync regression probe: build as a console executable and run with no arguments. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define DEADLINE 5000
#define ROUNDS 128

static void require(BOOL success, const char *what)
{
    if (success) return;
    fprintf(stderr, "msync: %s failed (Win32 error %lu)\n", what, GetLastError());
    exit(1);
}

static void expect(const char *what, DWORD actual, DWORD expected)
{
    DWORD err = actual == WAIT_FAILED ? GetLastError() : 0;
    if (actual == expected) return;
    fprintf(stderr, "msync: %s: got %#lx, expected %#lx (wait error %lu)\n",
            what, actual, expected, err);
    exit(1);
}

static void wait_for(const char *what, HANDLE handle)
{
    expect(what, WaitForSingleObject(handle, DEADLINE), WAIT_OBJECT_0);
}

static HANDLE event(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL ready)
{
    HANDLE handle = CreateEventW(sa, manual, ready, NULL);
    require(handle != NULL, "CreateEventW");
    return handle;
}

static HANDLE start(LPTHREAD_START_ROUTINE proc, void *arg)
{
    HANDLE thread = CreateThread(NULL, 0, proc, arg, 0, NULL);
    require(thread != NULL, "CreateThread");
    return thread;
}

static void join(const char *what, HANDLE thread)
{
    wait_for(what, thread);
    CloseHandle(thread);
}

static void signal_event(HANDLE handle)
{
    require(SetEvent(handle), "SetEvent");
}

/* Favor parking the waiter in some rounds, but never assume it has parked. */
static void give_waiter_a_turn(void)
{
    Sleep(1);
}

struct handoff
{
    HANDLE ready, request, reply;
};

static DWORD WINAPI handoff_worker(void *arg)
{
    const struct handoff *h = arg;
    unsigned i;

    HANDLE handles[] = {event(NULL, TRUE, FALSE), h->request};
    for (i = 0; i < ROUNDS; ++i)
    {
        if (i % 16 == 1)
            expect("WaitAny timeout before rearm", WaitForMultipleObjects(2, handles, FALSE, 1), WAIT_TIMEOUT);
        signal_event(h->ready);
        if (i & 1)
            expect("WaitAny after rearm", WaitForMultipleObjects(2, handles, FALSE, DEADLINE), WAIT_OBJECT_0 + 1);
        else
            expect("handoff worker waiting for auto-reset event",
                   WaitForSingleObject(h->request, INFINITE), WAIT_OBJECT_0);
        if (i % 16 == 8) give_waiter_a_turn();
        require(ReleaseSemaphore(h->reply, 1, NULL), "handoff ReleaseSemaphore");
    }
    CloseHandle(handles[0]);
    return 0;
}

static void test_handoff(void)
{
    struct handoff h = {event(NULL, FALSE, FALSE), event(NULL, FALSE, FALSE),
                        CreateSemaphoreW(NULL, 0, 1, NULL)};
    HANDLE worker;
    unsigned i;

    require(h.reply != NULL, "CreateSemaphoreW");
    worker = start(handoff_worker, &h);
    for (i = 0; i < ROUNDS; ++i)
    {
        wait_for("handoff worker readiness", h.ready);
        if (i % 16 < 2) give_waiter_a_turn();
        signal_event(h.request);
        wait_for("handoff parent waiting for semaphore", h.reply);
    }
    join("handoff worker exit", worker);
    expect("handoff event consumed", WaitForSingleObject(h.request, 0), WAIT_TIMEOUT);
    expect("handoff semaphore consumed", WaitForSingleObject(h.reply, 0), WAIT_TIMEOUT);
    CloseHandle(h.reply);
    CloseHandle(h.request);
    CloseHandle(h.ready);
}

struct object_wait
{
    HANDLE objects[2], ready, abandoned_mutex;
    const char *label;
};

static DWORD WINAPI object_worker(void *arg)
{
    const struct object_wait *w = arg;
    DWORD result;

    signal_event(w->ready);
    if (w->objects[1])
        result = WaitForMultipleObjects(2, w->objects, w->abandoned_mutex != NULL, DEADLINE);
    else
        result = WaitForSingleObject(w->objects[0], DEADLINE);

    if (!w->abandoned_mutex) expect(w->label, result, WAIT_OBJECT_0);
    else
    {
        /* WaitAll reports abandonment without an index requirement. */
        if (!w->objects[1] || result != WAIT_ABANDONED_0 + 1)
            expect(w->label, result, WAIT_ABANDONED_0);
        require(ReleaseMutex(w->abandoned_mutex), "release acquired abandoned mutex");
    }
    return 0;
}

static void test_timeouts_and_mixed_waiters(void)
{
    HANDLE target = event(NULL, TRUE, FALSE), other = event(NULL, TRUE, FALSE);
    struct object_wait waits[] =
    {
        {{target, NULL}, event(NULL, FALSE, FALSE), NULL, "mixed direct waiter 1"},
        {{target, other}, event(NULL, FALSE, FALSE), NULL, "mixed WaitAny waiter"},
        {{target, NULL}, event(NULL, FALSE, FALSE), NULL, "mixed direct waiter 2"},
    };
    HANDLE workers[ARRAYSIZE(waits)];
    ULONGLONG before, elapsed;
    unsigned i;

    expect("unsignaled zero poll", WaitForSingleObject(target, 0), WAIT_TIMEOUT);
    expect("unsignaled WaitAll poll", WaitForMultipleObjects(2, waits[1].objects, TRUE, 0), WAIT_TIMEOUT);
    expect("unsignaled alertable zero poll", WaitForSingleObjectEx(target, 0, TRUE), WAIT_TIMEOUT);
    before = GetTickCount64();
    expect("finite unsignaled wait", WaitForSingleObject(target, 64), WAIT_TIMEOUT);
    elapsed = GetTickCount64() - before;
    if (elapsed < 32)
    {
        fprintf(stderr, "msync: 64 ms wait timed out after only %llu ms\n", elapsed);
        exit(1);
    }

    /* Reuse the timed-out object; one manual-reset signal must wake all three. */
    for (i = 0; i < ARRAYSIZE(waits); ++i) workers[i] = start(object_worker, &waits[i]);
    for (i = 0; i < ARRAYSIZE(waits); ++i) wait_for("mixed waiter readiness", waits[i].ready);
    give_waiter_a_turn();
    signal_event(target);
    for (i = 0; i < ARRAYSIZE(waits); ++i)
    {
        join(waits[i].label, workers[i]);
        CloseHandle(waits[i].ready);
    }
    expect("signaled zero poll", WaitForSingleObject(target, 0), WAIT_OBJECT_0);
    require(ResetEvent(target), "ResetEvent");
    expect("reset zero poll", WaitForSingleObject(target, 0), WAIT_TIMEOUT);
    CloseHandle(other);
    CloseHandle(target);
}

struct owner
{
    HANDLE mutex, ready, leave;
};

static DWORD WINAPI mutex_owner(void *arg)
{
    const struct owner *owner = arg;

    wait_for("mutex owner acquisition", owner->mutex);
    signal_event(owner->ready);
    wait_for("mutex owner exit gate", owner->leave);
    return 0; /* intentionally leave the mutex owned */
}

static void test_abandonment(BOOL all, BOOL poll)
{
    HANDLE mutex = CreateMutexW(NULL, FALSE, NULL), owner_thread, waiter_thread;
    HANDLE independent = all ? event(NULL, FALSE, TRUE) : NULL;
    struct owner owner = {mutex, event(NULL, FALSE, FALSE), event(NULL, FALSE, FALSE)};
    struct object_wait waiter = {{all ? independent : mutex, all ? mutex : NULL},
                                 event(NULL, FALSE, FALSE), mutex,
                                 all ? "abandoned mutex WaitAll" : "abandoned mutex direct wait"};

    require(mutex != NULL, "CreateMutexW");
    owner_thread = start(mutex_owner, &owner);
    wait_for("mutex owner readiness", owner.ready);
    if (all)
        expect("WaitAll poll while mutex owned", WaitForMultipleObjects(2, waiter.objects, TRUE, 0), WAIT_TIMEOUT);
    if (poll)
    {
        signal_event(owner.leave);
        join("abandoning owner exit", owner_thread);
        expect("WaitAll poll after owner exit", WaitForMultipleObjects(2, waiter.objects, TRUE, 0), WAIT_ABANDONED_0);
        require(ReleaseMutex(mutex), "release polled abandoned mutex");
    }
    else
    {
        waiter_thread = start(object_worker, &waiter);
        wait_for("abandoned mutex waiter readiness", waiter.ready);
        give_waiter_a_turn();
        signal_event(owner.leave);
        join("abandoning owner exit", owner_thread);
        join(waiter.label, waiter_thread);
    }
    if (all)
    {
        expect("WaitAll consumed independent ready event", WaitForSingleObject(independent, 0), WAIT_TIMEOUT);
        CloseHandle(independent);
    }
    expect("released mutex is available and no longer abandoned", WaitForSingleObject(mutex, 0), WAIT_OBJECT_0);
    require(ReleaseMutex(mutex), "release recovered mutex");
    CloseHandle(waiter.ready);
    CloseHandle(owner.leave);
    CloseHandle(owner.ready);
    CloseHandle(mutex);
}

static HANDLE handle_arg(const char *arg)
{
    return (HANDLE)(ULONG_PTR)strtoull(arg, NULL, 10);
}

static int child(char **args)
{
    HANDLE ready = handle_arg(args[0]), request = handle_arg(args[1]), reply = handle_arg(args[2]);

    signal_event(ready);
    wait_for("child waiting for parent signal", request);
    give_waiter_a_turn();
    signal_event(reply);
    return 0;
}

static void test_cross_process(void)
{
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    struct handoff h = {event(&inherit, FALSE, FALSE), event(&inherit, FALSE, FALSE),
                        event(&inherit, FALSE, FALSE)};
    STARTUPINFOW si = {.cb = sizeof(si)};
    PROCESS_INFORMATION pi;
    static WCHAR path[32768];
    WCHAR cmd[100];
    DWORD code, len = GetModuleFileNameW(NULL, path, ARRAYSIZE(path));

    require(len && len < ARRAYSIZE(path), "GetModuleFileNameW");
    swprintf(cmd, ARRAYSIZE(cmd), L"msync.exe --child %llu %llu %llu",
             (unsigned long long)(ULONG_PTR)h.ready, (unsigned long long)(ULONG_PTR)h.request,
             (unsigned long long)(ULONG_PTR)h.reply);
    require(CreateProcessW(path, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi), "CreateProcessW");
    CloseHandle(pi.hThread);
    wait_for("cross-process child readiness", h.ready);
    give_waiter_a_turn();
    signal_event(h.request);
    wait_for("parent waiting for child signal", h.reply);
    wait_for("cross-process child exit", pi.hProcess);
    require(GetExitCodeProcess(pi.hProcess, &code), "GetExitCodeProcess");
    if (code)
    {
        fprintf(stderr, "msync: child exited with code %lu\n", code);
        exit(1);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(h.reply);
    CloseHandle(h.request);
    CloseHandle(h.ready);
}

struct alertable_wait
{
    HANDLE ready, target;
    unsigned calls;
};

static void CALLBACK apc(ULONG_PTR arg)
{
    ++((struct alertable_wait *)arg)->calls;
}

static DWORD WINAPI alertable_worker(void *arg)
{
    struct alertable_wait *w = arg;

    signal_event(w->ready);
    expect("APC interrupts alertable wait", WaitForSingleObjectEx(w->target, DEADLINE, TRUE), WAIT_IO_COMPLETION);
    if (w->calls != 1)
    {
        fprintf(stderr, "msync: expected one APC callback, got %u\n", w->calls);
        exit(1);
    }
    signal_event(w->ready);
    wait_for("direct wait after APC", w->target);
    return 0;
}

static void test_alertable(void)
{
    struct alertable_wait w = {event(NULL, FALSE, FALSE), event(NULL, FALSE, FALSE), 0};
    HANDLE worker = start(alertable_worker, &w);

    wait_for("alertable waiter readiness", w.ready);
    give_waiter_a_turn();
    require(QueueUserAPC(apc, worker, (ULONG_PTR)&w) != 0, "QueueUserAPC");
    wait_for("post-APC direct waiter readiness", w.ready);
    give_waiter_a_turn();
    signal_event(w.target);
    join("alertable worker exit", worker);
    CloseHandle(w.target);
    CloseHandle(w.ready);
}

static DWORD WINAPI watchdog(void *arg)
{
    (void)arg;
    Sleep(20000);
    fprintf(stderr, "msync: watchdog expired (a wait did not honor its deadline)\n");
    TerminateProcess(GetCurrentProcess(), 1);
    return 1;
}

int main(int argc, char **argv)
{
    CloseHandle(start(watchdog, NULL));
    if (argc == 5 && !strcmp(argv[1], "--child")) return child(argv + 2);
    if (argc != 1)
    {
        fprintf(stderr, "usage: msync.exe\n");
        return 1;
    }
    test_handoff();
    test_timeouts_and_mixed_waiters();
    test_abandonment(FALSE, FALSE);
    test_abandonment(TRUE, FALSE);
    test_abandonment(TRUE, TRUE);
    test_cross_process();
    test_alertable();
    puts("msync: ok");
    return 0;
}
