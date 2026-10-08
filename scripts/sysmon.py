#!/usr/bin/env python3
"""
Zbar System Monitor Plugin
Shows CPU usage, used RAM and used disk space.
"""
import os
import subprocess
import sys
import time

# ============================================================================
# PLUGIN CONFIGURATION
# ============================================================================
ICON_CPU = "\uf2db"       # nf-fa-microchip
ICON_RAM = "\U000F035B"  # nf-md-memory
ICON_DISK = "\U000F02CA" # nf-md-harddisk

DISK_PATH = "/"
CPU_SAMPLE_SECONDS = 0.15

# ============================================================================
# HELPERS
# ============================================================================


def read_cpu_times():
    """Returns (idle, total) jiffies from /proc/stat."""
    with open("/proc/stat", "r") as f:
        fields = f.readline().split()
    values = [int(v) for v in fields[1:]]
    idle = values[3]
    if len(values) > 4:
        idle += values[4]  # iowait also counts as idle for our purposes
    return idle, sum(values)


def cpu_percent():
    """CPU usage percentage sampled over a short interval."""
    try:
        idle1, total1 = read_cpu_times()
        time.sleep(CPU_SAMPLE_SECONDS)
        idle2, total2 = read_cpu_times()
        delta_total = total2 - total1
        delta_idle = idle2 - idle1
        if delta_total <= 0:
            return 0
        pct = int(round(100.0 * (delta_total - delta_idle) / delta_total))
        return max(0, min(100, pct))
    except (OSError, IndexError, ValueError):
        return 0


def meminfo():
    """Returns (used_gb, total_gb) or (0, 0) on failure."""
    total_kb = available_kb = None
    try:
        with open("/proc/meminfo", "r") as f:
            for line in f:
                if line.startswith("MemTotal:"):
                    total_kb = int(line.split()[1])
                elif line.startswith("MemAvailable:"):
                    available_kb = int(line.split()[1])
                if total_kb is not None and available_kb is not None:
                    break
    except (OSError, ValueError):
        return 0.0, 0.0
    if total_kb is None or available_kb is None:
        return 0.0, 0.0
    used = (total_kb - available_kb) / (1024 * 1024)
    total = total_kb / (1024 * 1024)
    return used, total


def disk_usage_gb(path=DISK_PATH):
    """Returns (used_gb, total_gb) for the filesystem holding path."""
    try:
        st = os.statvfs(path)
    except OSError:
        return 0.0, 0.0
    total = st.f_blocks * st.f_frsize / (1024**3)
    used = (st.f_blocks - st.f_bfree) * st.f_frsize / (1024**3)
    return used, total


def uptime_str():
    try:
        with open("/proc/uptime", "r") as f:
            seconds = int(float(f.read().split()[0]))
    except (OSError, ValueError):
        return "--"
    days, rem = divmod(seconds, 86400)
    hours, rem = divmod(rem, 3600)
    minutes = rem // 60
    if days:
        return f"{days}d {hours}h {minutes}m"
    if hours:
        return f"{hours}h {minutes}m"
    return f"{minutes}m"


def load_avg():
    try:
        with open("/proc/loadavg", "r") as f:
            return " ".join(f.read().split()[:3])
    except OSError:
        return "--"


def find_zmenu():
    """Find zmenu executable (same lookup as the weather plugin)."""
    paths = [
        os.path.expanduser("~/Desktop/zmenu/build/zmenu"),
        "/usr/local/bin/zmenu",
        "/usr/bin/zmenu",
    ]
    for p in paths:
        if os.path.exists(p) and os.access(p, os.X_OK):
            return p
    return None


# ============================================================================
# MAIN PLUGIN FUNCTIONS
# ============================================================================


def send_message():
    """Generate the bar line: CPU%, used RAM and used disk."""
    ram_used, _ = meminfo()
    disk_used, _ = disk_usage_gb()
    print(f"{ICON_CPU} {cpu_percent()}%  {ICON_RAM} {ram_used:.1f}GB  "
          f"{ICON_DISK} {disk_used:.1f}GB")


def click_action():
    """Right click: show detailed stats in a zmenu menu."""
    zmenu = find_zmenu()
    if not zmenu:
        return

    ram_used, ram_total = meminfo()
    disk_used, disk_total = disk_usage_gb()
    lines = [
        f"CPU: {cpu_percent()}%   Load: {load_avg()}",
        f"RAM: {ram_used:.1f}GB / {ram_total:.1f}GB",
        f"Disk {DISK_PATH}: {disk_used:.1f}GB / {disk_total:.1f}GB",
        f"Uptime: {uptime_str()}",
    ]
    try:
        subprocess.run(
            [zmenu, "-d"],
            input="\n".join(lines),
            capture_output=True,
            text=True,
            timeout=60,
        )
    except Exception:
        pass


# ============================================================================
# ENTRY POINT
# ============================================================================

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--click":
        click_action()
    else:
        send_message()
