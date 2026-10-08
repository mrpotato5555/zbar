#!/usr/bin/env python3
"""
Zbar Bluetooth Plugin
Shows the adapter state and the connected device (with battery when
available), and offers connect/disconnect actions via zmenu.
"""
import os
import re
import subprocess
import sys

# ============================================================================
# PLUGIN CONFIGURATION
# ============================================================================
ICON_ON = "\U000F00A9"  # nf-md-bluetooth
ICON_OFF = "\U000F00AA" # nf-md-bluetooth-off
NAME_MAX_LEN = 24
COMMAND_TIMEOUT = 3

# ============================================================================
# HELPERS
# ============================================================================


def bluetoothctl(args, timeout=COMMAND_TIMEOUT):
    """Run bluetoothctl non-interactively; None on any failure."""
    try:
        return subprocess.run(
            ["bluetoothctl"] + args,
            capture_output=True,
            text=True,
            timeout=timeout,
        )
    except Exception:
        return None


def adapter_powered():
    """True/False for the adapter power state, None when unavailable."""
    result = bluetoothctl(["show"])
    if not result or result.returncode != 0:
        return None
    for line in result.stdout.splitlines():
        line = line.strip()
        if line.startswith("Powered:"):
            return line.split(":", 1)[1].strip().lower() == "yes"
    return None


def parse_devices(output):
    """Parse 'Device XX:XX:.. Name' lines into (mac, name) tuples."""
    devices = []
    if not output:
        return devices
    for line in output.splitlines():
        parts = line.split(" ", 2)
        if len(parts) >= 3 and parts[0] == "Device":
            devices.append((parts[1], parts[2].strip()))
    return devices


def connected_devices():
    result = bluetoothctl(["devices", "Connected"])
    if not result or result.returncode != 0:
        return []
    return parse_devices(result.stdout)


def paired_devices():
    result = bluetoothctl(["devices", "Paired"])
    if not result or result.returncode != 0:
        return []
    return parse_devices(result.stdout)


def battery_percentage(mac):
    """Battery level from 'bluetoothctl info', when the device reports it."""
    result = bluetoothctl(["info", mac])
    if not result:
        return None
    for line in result.stdout.splitlines():
        line = line.strip()
        if line.startswith("Battery Percentage:"):
            match = re.search(r"\((\d+)\)", line)
            if match:
                return int(match.group(1))
    return None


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
    """Generate the bar line."""
    powered = adapter_powered()
    if powered is None:
        return  # bluetoothctl unavailable: render nothing

    if not powered:
        print(ICON_OFF)
        return

    devices = connected_devices()
    if not devices:
        print(ICON_ON)
        return

    mac, name = devices[0]
    if len(name) > NAME_MAX_LEN:
        name = name[: NAME_MAX_LEN - 1] + "…"

    line = f"{ICON_ON} {name}"
    if len(devices) > 1:
        line += f" +{len(devices) - 1}"
    battery = battery_percentage(mac)
    if battery is not None:
        line += f" {battery}%"
    print(line)


def click_action():
    """Right click: power toggle and connect/disconnect menu via zmenu."""
    powered = adapter_powered()
    if powered is None:
        return

    zmenu = find_zmenu()
    power_action = "off" if powered else "on"

    # Without a menu, at least make right click toggle the adapter.
    if not zmenu:
        bluetoothctl(["power", power_action], timeout=10)
        return

    items = [(f"Power {power_action}", ["power", power_action])]
    if powered:
        connected = {mac for mac, _ in connected_devices()}
        for mac, name in paired_devices():
            if mac in connected:
                items.append((f"Disconnect {name}", ["disconnect", mac]))
            else:
                items.append((f"Connect {name}", ["connect", mac]))

    menu = "\n".join(label for label, _ in items)
    try:
        result = subprocess.run(
            [zmenu, "-d"],
            input=menu,
            capture_output=True,
            text=True,
            timeout=90,
        )
    except Exception:
        return

    if result.returncode != 0:
        return
    selected = result.stdout.strip()
    for label, args in items:
        if label == selected:
            bluetoothctl(args, timeout=15)
            break


# ============================================================================
# ENTRY POINT
# ============================================================================

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--click":
        click_action()
    else:
        send_message()
