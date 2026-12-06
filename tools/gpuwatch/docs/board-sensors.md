# Correcting board temperature sensors

gpuwatch reads temperatures from hwmon in sysfs (`tempN_input`), as the
kernel reports them. A board sensor that reads wrong, such as a Super I/O
input that shows 13 °C beside a case at 25 °C, is best corrected where
the reading is made: in the chip, through its driver. Every program then
sees the corrected value: gpuwatch, `sensors`, the desktop's system
monitor and the board's own fan control.

gpuwatch has no offset of its own for that reason. Its sensor file only
names, hides and groups sensors (see [Data sources](../README.md#data-sources)).

## Offset or wrong type?

An offset helps only when the error is a constant shift. Two other faults
look similar at a glance:

- **Wrong sensor type.** The input expects a thermistor while the board
  has a diode there, or the other way round. The reading follows the
  real temperature, but along a different curve: an offset fits it at
  one temperature only.
- **Nothing connected.** The input floats and reads a fixed or random
  value, often below 10 °C or far above 100 °C, or one that falls while
  the machine warms up. No correction helps; hide the sensor instead
  (`temp.<chip>.tempN.show = hide`). The kernel's documentation of the
  nct6775 driver names such a case: CPUTIN on various ASUS boards.

To tell them apart, compare the input with a reference over a range of
temperatures, for example CPUTIN with the CPU's PECI reading from idle to
a few minutes of full load. A difference that stays the same is an
offset. A difference that grows or shrinks with the load points to the
sensor type, or to an input that measures something else.

## Where to correct it

### Nuvoton Super I/O (nct6775 driver)

The nct6775 driver covers the NCT67xx chips of many desktop boards
(`nct6775` up to `nct6799` as the hwmon name). For the chip's direct
inputs it offers two files per channel, described in the kernel's
[nct6775.rst](https://docs.kernel.org/hwmon/nct6775.html) and
[sysfs-interface.rst](https://docs.kernel.org/hwmon/sysfs-interface.html):

| File | Meaning |
|---|---|
| `tempN_offset` | Offset that the chip adds to the reading, in millidegrees Celsius; whole degrees from -128 to 127 °C, the driver rounds to them |
| `tempN_type` | Sensor type of the input: `1` CPU diode, `3` thermal diode, `4` thermistor |

Only the direct inputs have them: SYSTIN, CPUTIN and AUXTIN0 to AUXTIN3
on an NCT6798D, temp1 to temp6 there. Readings that do not come from an
input of the chip have neither file: PECI, the PCH values, and on some
chips also inputs further down such as AUXTIN4. They are listed with:

```sh
d=$(grep -l '^nct67' /sys/class/hwmon/hwmon*/name | head -n1 | xargs dirname)
for f in "$d"/temp*_input; do
    n=${f%_input}
    printf '%-8s %-24s %7s %7s %s\n' "${n##*/}" "$(cat "$n"_label 2>/dev/null)" \
        "$(cat "$f")" "$(cat "$n"_offset 2>/dev/null || echo -)" \
        "$(cat "$n"_type 2>/dev/null || echo -)"
done
```

The chip applies the offset itself, so `tempN_input` reads the corrected
value right after the write, and the board's fan control works with it
too. Writing an input that reads 3 °C too low:

```sh
echo 3000 > /sys/class/hwmon/hwmonX/temp2_offset
```

The type is set by the board's firmware to match the wiring. Changing it
changes how the chip converts the input, for the firmware's fan control
as well; it is worth trying only when the comparison above points to a
wrong type.

Both files belong to root (mode 0644): reading needs no privilege,
writing does. The driver does not keep a value across a reboot, and the
firmware may set the registers again at boot, so a correction has to be
applied at every boot. Two ways do that, both installed by root:

- **A udev rule**, applied when the hwmon device appears. The hwmon
  number can change from boot to boot, so the rule matches the name;
  with two chips of the same name, add the platform device
  (`KERNELS=="nct6775.*"`, from `readlink /sys/class/hwmon/hwmonX/device`):

  ```
  # /etc/udev/rules.d/90-board-sensors.rules
  ACTION=="add", SUBSYSTEM=="hwmon", ATTR{name}=="nct6798", ATTR{temp2_offset}="3000"
  ```

- **A `set` line for lm_sensors**, in degrees, applied by `sensors -s`
  (as root). Many distributions run it at boot through the lm_sensors
  service; without that service it has to be run some other way.

  ```
  # /etc/sensors.d/board.conf
  chip "nct6798-*"
      set temp2_offset 3
  ```

### Not a correction: `compute` in sensors.conf

lm_sensors can also correct a reading with a `compute` line in
`sensors3.conf` or `/etc/sensors.d/`:

```
chip "nct6798-*"
    compute temp2 @+3, @-3
```

That correction is made by libsensors when a program reads the value
through it: `sensors` and other libsensors users show it, programs that
read sysfs do not. gpuwatch reads sysfs and shows the uncorrected value.
The same holds for `label` lines: gpuwatch names sensors in its own
sensor file.

### Other chips

Other hwmon drivers offer `tempN_offset` where their chip has the
register (some ITE chips through `it87`, for example). Where a chip has
none, the correction can only be made in the program that reads the
value, which gpuwatch does not do.
