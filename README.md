# ZBar

A minimalist and performant status bar written in C for Wayland compositors (with layer-shell support), designed to be lightweight and highly configurable.

## Features

- **Wayland Native**: Uses `wlr-layer-shell` for seamless integration
- **Zurin Integration**: UNIX socket-based control for workspaces and window focus for integration with the Zurin compositor
- **Modular Widgets**:
  - Workspaces (interactive)
  - Window Title
  - Python Integrations (dynamic output, run in the background)
  - System Indicators (Volume, Network, Battery, Clock)
- **Runtime Configuration**: TOML-based configuration for appearance and scripts
- **Tooltips**: hover hints for the expanded content of each widget
- **Configurable Opacity**: bar background alpha via `background_opacity`

## Dependencies

### Required

| Package | Description |
|---------|-------------|
| [wayland](https://wayland.freedesktop.org/) | Wayland core libraries |
| [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols) | Wayland protocol definitions |
| [python3](https://www.python.org/) | Required at runtime: plugin scripts run via `python3` |
| [nerd-fonts](https://www.nerdfonts.com/) | Font support for icons and special characters |

### Runtime tools (not linked at build time)

| Tool | Description |
|------|-------------|
| `pactl` | Volume widget (PulseAudio or PipeWire's pulse layer) |
| `busctl` | Used by the bundled music plugin (MPRIS in systemd) |
| `bluetoothctl` | Used by the bundled Bluetooth plugin (BlueZ) |
| `zmenu` | Optional: interactive menus for weather/sysmon/bluetooth plugins |

### Optional

| Package | Description |
|---------|-------------|
| [zurin](https://git.vortexia.wiki/sandro/zurin) | Zurin compositor integration |

### Build Tools

- CMake 3.12+
- pkg-config
- GCC or Clang
- wayland-scanner

## Building

```bash
# Create build directory
mkdir build && cd build

# Configure (installs to /usr/bin by default)
cmake ..

# Build
make -j$(nproc)

# Install: binary to /usr/bin, config + plugin scripts to ~/.config/zbar/
# (the directory is created automatically if it does not exist)
sudo make install
```

> If you configured with an older CMake cache (default `/usr/local`), reset
> the prefix with `cmake -DCMAKE_INSTALL_PREFIX=/usr ..` before installing.

## Running

```bash
zbar
```

### Reloading the config

zbar re-reads `~/.config/zbar/config.toml` on `SIGHUP` (appearance and
scripts; the bar is rebuilt in place). If the new file fails to parse, the
current configuration stays active.

```bash
kill -HUP "$(pidof zbar)"
```

## Configuration

The installer copies `config.toml` and the plugin scripts to
`~/.config/zbar/` (and `~/.config/zbar/scripts/`). Edit
`~/.config/zbar/config.toml` to adjust appearance and scripts.
Add the plugins you want to `~/.config/zbar/scripts`.

### Example Configuration

```toml
[appearance]
height = 32
gaps_out = 8
border_width = 2
border_color = "#1e3a5f"
background_color = "#0a1628"
# 0 = fully transparent, 100 = fully opaque (default)
background_opacity = 100
font = "Mononoki Nerd Font 11"

[scripts]
music = "music.py"
weather = "weather.py"
sysmon = "sysmon.py"
bluetooth = "bluetooth.py"
```


## License

GPLv3. See `LICENSE` file.

## Contributing

Contributions are welcome! This project aims to complement the Zurin compositor ecosystem.
