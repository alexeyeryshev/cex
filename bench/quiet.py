"""The load of the Mac. The benchmarks use it to wait for a quiet moment, and to write down how quiet it was.

Only the fast cores count. macOS gives them to each busy program first. If other programs hold them, a new process starts on a
slow core, and a short command then needs up to 70 % more time, also when two thirds of all cores have no work.
"""
import ctypes, subprocess, time

libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
host = libc.mach_host_self()
FAST = int(subprocess.check_output(["sysctl", "-n", "hw.perflevel0.logicalcpu"]))  # They have the highest numbers.

def ticks():
    """For each fast core the time since the start of the Mac, in ticks: user, system, idle, nice."""
    cores, data, size = ctypes.c_uint32(), ctypes.POINTER(ctypes.c_uint32)(), ctypes.c_uint32()
    if libc.host_processor_info(host, 2, ctypes.byref(cores), ctypes.byref(data), ctypes.byref(size)):  # 2: PROCESSOR_CPU_LOAD_INFO.
        raise OSError("host_processor_info")
    fast = [data[4 * core:4 * core + 4] for core in range(cores.value - FAST, cores.value)]
    libc.vm_deallocate(libc.mach_task_self(), data, ctypes.c_size_t(4 * size.value))
    return fast

def idle(seconds=0.15):
    """The part of the time in which the fast cores had no work, in percent."""
    before = ticks(); time.sleep(seconds)
    used = [[(b - a) % 2**32 for a, b in zip(*core)] for core in zip(before, ticks())]
    return 100 * sum(u[2] for u in used) / max(sum(map(sum, used)), 1)

def wait(percent):
    """Waits until the fast cores are idle for at least `percent` of the time. Returns how much they are idle."""
    while (now := idle()) < percent: pass
    return now

def sample(run, percent, rest=0):
    """Calls `run` when the Mac is quiet, and again if other work came in this time. Returns its result and how much the fast cores were idle."""
    while True:
        time.sleep(max(rest - 0.15, 0))
        before = wait(percent)
        result = run()
        if (free := min(before, idle())) >= percent: return result, free
