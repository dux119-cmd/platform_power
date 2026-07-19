# platform_power

Prints platform power draw in watts via Intel RAPL.

Prefers the `psys` domain (full-platform, Skylake+ with PMIC), falls back to
`package-*` (CPU package only) if `psys` is unavailable.

## Requirements

`/sys/class/powercap/intel-rapl*/energy_uj` must be world-readable. This can be
adjusted using a udev rule:

```
sudo nano /etc/udev/rules.d/90-rapl-permissions.rules
```

Add the follow single line:
```
SUBSYSTEM=="powercap", ACTION=="add", RUN+="/bin/chmod -R a+rX /sys%p"
```

Run the following:
```sh
sudo udevadm control --reload-rules
sudo udevadm trigger --action=add -s powercap
```

## Build

```sh
g++ -std=c++23 -Os -fno-exceptions -fno-rtti -s -o platform_power platform_power.cpp
sudo cp platform_power /usr/local/bin/
```

## Example usage as a fastfetch line item (added as a module in `~/.config/fastfetch/config.jsonc`):

```json
    {
       "type": "command",
       "key": "Usage",
       "text": "echo \"Load $(awk '{print $1}' /proc/loadavg), $(platform_power), $(( $(cat /sys/class/thermal/thermal_zone*/temp | sort -rn | head -1) / 1000 ))°C\""
    },
```

Trailing `.bashrc` command:
```shell
fastfetch
echo
fortune wisdom literature art medicine | cowsay -r -C -W 65 | lolcat -t -p 8
```

![fastfetch-usage-example](./assets/usage-in-fastfetch.png)

## License

GPL-3.0-or-later © 2026 duxcmd

