# it87 fan control programming guide

The it87 driver provides manual PWM, full-speed override and hardware
automatic fan control through Linux hwmon sysfs. The available automatic
curve depends on the controller and its firmware.

## Controller interfaces

The listed counts are controller capacities, not a guarantee that every
channel is wired or enabled on a particular motherboard.

| Interface | Controller family | PWM channels |
|---|---|---:|
| Legacy four-point | IT8705F rev 0–2, IT8712F rev 0–7 | Up to 3 |
| Legacy, fixed PWM / firmware automatic | IT8705F rev 3+, IT8712F rev 8+, IT8716F, IT8718F, IT8720F, IT8726F, IT8736F, IT8781F, IT8782F, IT8783E/F | Up to 3 |
| Conventional single ramp | IT8603E/IT8623E, IT8606E, IT8607E, IT8655E, IT8721F, IT8728F, IT8738E, IT8771E, IT8772E, IT8785E, IT8786E, IT8790E, IT8792E, IT8795E, IT87952E | Up to 3 |
| Conventional single ramp | IT8732F | Up to 4 |
| Conventional single ramp | IT8613E, IT8622E | Up to 5 |
| Conventional single ramp | IT8620E, IT8625E, IT8628E, IT8665E | Up to 6 |
| Native additive | IT8686E, IT8688E rev 0/1 | Up to 6 |
| Native coordinate | IT8688E rev 2+, IT8689E, IT8696E, IT8698E | Up to 6 |
| H2RAM G1 | IT8790E, IT8792E/IT8795E with G1 firmware | Up to 3 |
| H2RAM G2 | IT8792E/IT8795E, firmware 00.01/00.03/00.04 | Up to 3 |
| H2RAM G3 | IT8792E/IT8795E/IT87952E, firmware 01.00 | Up to 3 |
| IT57xx extension v1/v2 | G3 with the corresponding extension | +2 / up to +4 |

Native vector controls require a recognized Gigabyte platform; without
that detection these devices expose the conventional single-ramp interface.
H2RAM devices use the detected firmware engine when accessible and
supported; otherwise the conventional interface applies. The different
G2 firmware versions share the public curve interface. The IT57xx
extension channels appear as PWM4 onward on the parent G3 hwmon device.
Version 1 supports two extension channels; version 2 supports two through
ECIO or up to four through MMIO. The motherboard's fan configuration
determines how many are exposed.

See [Automatic fan curve attributes](it87-vector-control.md) for the full
vector attribute reference. Discover the sysfs attributes rather than
assuming the interface from the motherboard name alone.

## Common controls

| Attribute | Meaning |
|---|---|
| `pwmN_enable` | 0 = full-speed override; 1 = manual; 2 = hardware automatic / return control. |
| `pwmN` | PWM duty request, 0–255 (0–100%), writable in manual mode. |
| `pwmN_freq` | PWM frequency in Hz, where available. |
| `fanN_input` | Fan speed in RPM. |
| `fanN_min` | RPM alarm threshold, where available. |
| `fanN_alarm`, `fanN_beep`, `fanN_div` | Tachometer alarm, beep and divisor, where available. |

Older seven-bit PWM hardware accepts the same 0–255 scale but discards the
lowest bit; a manual request of 255 reads back as 254. Conventional frequency
control is shared through `pwm1_freq`, with a second writable selector
`pwm2_freq` on controllers that support it. The hardware selects the closest
available frequency. H2RAM G2/G3 and the IT57xx extensions do not expose
frequency control. Use firmware setup to select PWM or DC electrical mode;
this interface does not expose a PWM/DC mode switch. G3 and its
extensions expose only `fanN_input` for tachometer monitoring. On
conventional controllers where beep is available, the first exposed
fan beep attribute controls the shared fan beep bit; the divisor
attributes apply only to eight-bit tachometers.

The value returned by `pwmN` depends on the operating mode.

| Mode | PWM readback |
|---|---|
| 0 — Full speed | 255, independent of the underlying PWM register. |
| 1 — Manual | Controlled duty on the 0–255 scale. |
| 2 — Automatic, base H2RAM G2/G3 | Live firmware duty feedback. |
| 2 — Automatic, all other controllers | `ENODATA`. |

IT57xx extension channels report manual duty only while the driver owns
the flattened curve; otherwise mode 1 returns `ENODATA` as well.

On controllers that expose `pwmN_auto_start`, read that attribute for the
programmed Start PWM. Use `fanN_input` to monitor fan speed. An unavailable
duty reading does not mean zero duty or that the fan channel is absent.

### Select a device and channel

Hwmon numbering can change after reboot or driver reload. Identify the
controller by its `name` and use the board-specific mapping in
`Sensors configs/` to find the desired fan and temperature sources.

```sh
for h in /sys/class/hwmon/hwmon*; do
    [ -r "$h/name" ] || continue
    case "$(cat "$h/name")" in
        it86*|it87*) printf '%s: %s\n' "$h" "$(cat "$h/name")" ;;
    esac
done
```

The following examples use one channel already in automatic mode. Set
`H`, `N` and `SRC` to the actual device, PWM channel and valid temperature
selector. Run the setup and the appropriate example in the same dedicated shell
or script; `set -e` stops it on a failed write.
Use a noncritical fan, maintain adequate cooling, stop competing
fan-control processes and keep a copy of the original curve. The example
temperatures and duty values must be adapted to the cooling requirements
of the system.

```sh
set -e
H=/sys/class/hwmon/hwmonX  # Replace with the actual path
N=2                       # Replace with the desired channel
SRC=1                     # Replace with a valid physical source

pwm() {
    printf '%s\n' "$2" | sudo tee "$H/pwm${N}$1" >/dev/null
}
v() {
    pwm "_auto_vector${1}_$2" "$3"
}
show_curve() {
    for f in "$H"/pwm"${N}"_auto_*; do
        [ -r "$f" ] || continue
        value=$(cat "$f") || return
        printf '%s = %s\n' "${f##*/}" "$value"
    done
}

show_curve > original-curve.txt
cat original-curve.txt
```

`pwm` writes one field of the selected channel and `v` writes one
additional vector field. Temperatures are in millidegrees Celsius; PWM
values are duty counts, not percentages.

### Manual, full speed and automatic

These mode changes apply to all supported interfaces. Use mode 1 before
writing a duty. Mode 0 requests maximum output; it does not stop the fan.

```sh
pwm _enable 1
pwm '' 192                 # Approximately 75% duty
cat "$H/pwm${N}"
if [ -r "$H/fan${N}_input" ]; then
    cat "$H/fan${N}_input"
fi

pwm _enable 0             # Full speed
pwm _enable 2             # Restore the automatic configuration
```

To change a supported frequency selector, write the requested value in Hz
and read back the actual setting. For example, on a conventional controller:

```sh
printf '%s\n' 23437 | sudo tee "$H/pwm1_freq" >/dev/null
cat "$H/pwm1_freq"
```

A temporary override saves the configuration present on first takeover.
Changing between manual and full speed does not replace that snapshot.
Returning control restores the saved configuration, not necessarily the
original BIOS curve. For conventional controllers, an explicit transition
from a nonautomatic configuration also selects automatic mode after
validating the trip points. Automatic mode edits change the running hardware configuration;
releasing a subsequent override does not undo those edits.
The common curve interface also supports staged edits during owned
manual/full-speed overrides. Writing mode 2 validates and programs the
pending configuration; writing zero to `auto_curve_pending` discards it.

On suspend/resume and driver removal, the driver restores saved firmware
settings and, where appropriate, reapplies owned overrides on resume.
The interface does not save profiles to firmware or guarantee persistence
across reboot. Applications should save user-defined profiles separately
and read the current hardware configuration before modifying it.

## Conventional automatic interfaces

### Legacy four-point curve

IT8705F and IT8712F on the revisions listed above expose four temperature
points, three writable PWM points and a read-only fourth full-speed PWM
point. Use ascending temperature points and nondecreasing PWM values.
The first point also has an absolute hysteresis temperature.

| Attribute | Range |
|---|---|
| `pwmN_auto_channels_temp` | One-hot hwmon input mask (1, 2, 4 for temp1, temp2, temp3). |
| `pwmN_auto_pointK_temp` (K = 1–4) | −128000 to 127000 m°C |
| `pwmN_auto_pointK_pwm` (K = 1–3) | 0–255, seven-bit resolution |
| `pwmN_auto_point4_pwm` | Read-only full speed. |
| `pwmN_auto_point1_temp_hyst` | Absolute lower temperature, m°C. |

Example: four increasing points from 30°C to 65°C.

```sh
pwm _enable 0
pwm _auto_channels_temp "$((1 << (SRC - 1)))"
pwm _auto_point1_temp 30000
pwm _auto_point1_temp_hyst 28000
pwm _auto_point1_pwm 128
pwm _auto_point2_temp 40000
pwm _auto_point2_pwm 176
pwm _auto_point3_temp 50000
pwm _auto_point3_pwm 220
pwm _auto_point4_temp 65000
pwm _enable 2
```

Other legacy controllers expose manual/full-speed control and return to
their existing hardware automatic configuration where supported, but do
not expose writable curve points.

### Conventional single ramp

Newer conventional controllers use a selected temperature input, a Fan
Stop threshold, a ramp start point and a full-speed threshold. The
programmed start PWM is the baseline duty; the unsigned Q3 slope sets
the increase in PWM counts per degree Celsius.

| Attribute | Function / range |
|---|---|
| `pwmN_auto_channels_temp` | Standard hwmon temperature channel mask. |
| `pwmN_auto_source` | One-based chip-specific hardware selector. |
| `pwmN_auto_point1_temp` | Fan Stop threshold, m°C. |
| `pwmN_auto_point2_temp` | Ramp start temperature, m°C. |
| `pwmN_auto_point3_temp` | Full-speed temperature, m°C. |
| `pwmN_auto_start` | Start PWM, 0–255. |
| `pwmN_auto_slope` | Q3 slope, 0–127. |
| `pwmN_auto_point1_temp_hyst` | Absolute lower Fan Stop temperature, m°C. |

The trip points accept −128000 to 127000 m°C. The hysteresis difference
is limited to 31°C. Choose an enabled physical temperature input. The
conventional selector limit is 4 on IT8603/IT8623 and IT8622; 6 on IT8607, IT8613, IT8625,
IT8655 and IT8665; 7 on IT8686/IT8688/IT8689/IT8696/IT8698; and 3 on
the other conventional controllers.

Example: the normal ramp starts at 30°C and 144 counts, increases two
counts per degree and reaches the full-speed guard at 65°C.

```sh
pwm _enable 0
pwm _auto_point3_temp 65000
pwm _auto_source "$SRC"
pwm _auto_point1_temp 0
pwm _auto_point1_temp_hyst 0
pwm _auto_point2_temp 30000
pwm _auto_start 144
pwm _auto_slope 16
pwm _enable 2
show_curve
```

The manual duty and start PWM can share a register on newer native
controllers. In manual or full-speed override, automatic Start PWM
changes are staged separately until mode 2 is requested.

## Hardware vector interfaces

All four vector engines use the common main curve fields. The main
slope and additional slope magnitudes use Q3 fixed point:

    slope in PWM counts/°C = magnitude / 8
    duty in percent = PWM counts × 100 / 255

For example, a slope of 16 adds two PWM counts per degree, or about
0.78 percentage points/°C. The extra vector sign is separate:
`slope_negative=0` increases duty; `slope_negative=1` decreases duty.

The equations below describe ordinary settled operation away from
Fan Stop, full speed and saturation, with hysteresis set to zero.
They are not a software replacement for the controller's curve logic.
Keep thresholds ordered and calculated duties within 0–255.

### Common vector setup

Begin each vector-engine example with these settings. Hold full speed
while staging the automatic curve. Set the full-speed guard, then
disable native vectors, zero G2 slopes or park G3 coordinates before
replacing the main curve. After completing the appropriate
engine-specific example, select mode 2 to validate and apply the pending
curve (see the [coordinate editor](it87-vector-control.md#coordinate-editor-experimental)).

```sh
pwm _enable 0
pwm _auto_point3_temp 65000

for i in 1 2 3 4 5 6 7 8 9; do
    base="$H/pwm${N}_auto_vector${i}"
    [ -e "${base}_temp" ] || continue
    if [ -e "${base}_enable" ]; then
        v "$i" enable 0       # Native
    elif [ -e "${base}_pwm" ]; then
        v "$i" temp 90000     # G3: above the full-speed guard
        v "$i" pwm 255
        v "$i" slope 0
        v "$i" slope_negative 0
    else
        v "$i" slope 0        # G2
    fi
done

pwm _auto_source "$SRC"
pwm _auto_point1_temp 0
pwm _auto_point2_temp 30000
pwm _auto_start 144
pwm _auto_slope 16
pwm _auto_hyst_raw 0
```

The zero Fan Stop threshold in these examples keeps the fan running
with a valid positive temperature input. It is not a general bypass for
invalid sensors.

### Native additive — IT8686, IT8688 rev 0/1

Each of the three extra vectors independently selects its temperature
source, threshold, slope, sign, hysteresis and enable. Additional slopes
are accumulated with the main ramp rather than replacing it.

For a vector above its own threshold:

    contribution = sign × (magnitude / 8) × (temperature − threshold)

Below that threshold its contribution is zero when hysteresis is zero.
The main ramp and the contributions of enabled vectors are summed.
Maximum slope magnitude is 127; the main and per-vector hysteresis
codes range from 0 to 31.

Vector 3 also has a full-speed threshold driven by its own temperature
source. This guard requires vector 3 to be enabled but does not require
a nonzero slope.

Example: add two counts/°C above 40°C and subtract one count/°C above
50°C. Use vector 3 as a second full-speed guard at 60°C.

```sh
for i in 1 2 3; do
    v "$i" channels_temp "$SRC"
    v "$i" hyst_raw 0
done

v 1 temp 40000
v 1 slope 16
v 1 slope_negative 0

v 2 temp 50000
v 2 slope 8
v 2 slope_negative 1

v 3 temp 45000
v 3 slope 0
v 3 slope_negative 0
pwm _auto_vector_full_temp 60000

for i in 1 2 3; do
    v "$i" enable 1
done
pwm _enable 2
show_curve
```

With the same input for all vectors, at 55°C the nominal output is
144 + 50 + 30 − 5 = 219 counts. For an independent second guard, select
the appropriate physical source for vector 3.

### Native coordinate — IT8688 rev 2+, IT8689, IT8696, IT8698

Nine extra vectors define independent PWM anchors and slopes. All use
the main temperature selection and shared hysteresis. Each vector has
an enable bit. Maximum main and extra slope magnitude is 2047.

On warming, the latest enabled coordinate at or below the selected
temperature supplies the active segment; below the first enabled
coordinate the main ramp applies. For that segment:

    PWM = anchor + sign × (magnitude / 8) × (temperature − threshold)

Example: increase at two counts/°C from 30°C, four counts/°C from
40°C, then two counts/°C from 50°C. Choose matching anchors to avoid
unintended duty jumps.

```sh
v 1 temp 40000
v 1 pwm 164
v 1 slope 32
v 1 slope_negative 0

v 2 temp 50000
v 2 pwm 204
v 2 slope 16
v 2 slope_negative 0

v 1 enable 1
v 2 enable 1
pwm _enable 2
show_curve
```

At 55°C the nominal output is 204 + 10 = 214 counts. Unused native
coordinates remain disabled. On IT8688 rev 2+ and IT8689, the driver
temporarily disables the extra vectors during manual or full-speed
override and restores their enable state on return to automatic.

### H2RAM G1 — IT8790 / IT8792 / IT8795

G1 uses firmware SmartFan and conventional EC PWM control. Its
programmable firmware curve is not exposed through the vector
attributes. Use the common manual/full/automatic sequence.

SmartFan ownership is shared across the controller: firmware SmartFan
is suspended during software ownership of any channel and restored
when the last owned channel is released. Do not expect G1 automatic
curve processing to remain independent of an override on a sibling
channel.

### H2RAM G2 — IT8792 / IT8795, 00.01, 00.03, 00.04

The three additional vectors are signed slope changes, operating on
the main selected temperature. Their contributions are additive, like
the native additive engine. The shared hysteresis code is 0–15,
and the slope magnitude is 0–127.

G2 has no individual vector enable, PWM anchor, temperature source
or hysteresis field. A zero slope removes a vector's contribution.
H2RAM raw source selection refers to the firmware's aggregate physical
temperature mirrors (1–9). These are exposed as temp7–temp15 on the
secondary hwmon device; its existing EC temperature indices are unchanged.

Example: the same two slope changes as above, with the third unused.

```sh
v 1 temp 40000
v 1 slope_negative 0
v 1 slope 16

v 2 temp 50000
v 2 slope_negative 1
v 2 slope 8
pwm _enable 2
show_curve
```

G2 uses the main full-speed threshold only. Manual and full-speed
requests are implemented by temporarily flattening the hardware
curve using a private fixed temperature and clearing Fan Stop, rather
than disabling SmartFan globally. The original curve and private
temperature are restored upon release.

### H2RAM G3 and IT57xx extensions

G3 and its extensions have nine additional coordinates, each with a
threshold, anchor, Q3 magnitude (0–2047) and sign. They use one selected
temperature and a shared hysteresis code (0–15). On warming the
coordinate comparator uses a strict temperature-above-threshold
condition. Isolated active segments use their anchor and signed slope;
mixed signs need not behave like a general piecewise-linear evaluator.

Unlike native coordinates, G3 does not expose a vector enable bit.
Keep unused coordinates above the full-speed guard, with zero slope
and a safe anchor. Account for hysteresis when choosing their
thresholds; 100°C is not a special disable code.

Example: configure the same two increasing segments as for the native
coordinate engine. Place unused coordinates at 90°C, above the
65°C full-speed guard, with full-duty anchors.

```sh
v 1 pwm 164
v 1 slope 32
v 1 temp 40000

v 2 pwm 204
v 2 slope 16
v 2 temp 50000
pwm _enable 2
show_curve
```

The same attributes and programming sequence apply to the IT57xx
v1/v2 extension channels. They have tachometer readback but no
instantaneous automatic PWM feedback.

G3 and both IT57xx extension versions use the same private-temperature
override as G2. After the driver establishes a flat curve, a manual
duty update changes only Start PWM while the source and private
temperature remain intact. Each channel uses its own private
temperature, independent of physical sensor readings. The driver
restores the original private temperature and curve on release.
Synthetic temperature sources are not configurable through sysfs.

## Hysteresis and guards

Hysteresis reduces repeated changes around a temperature boundary.

| Engine | Hysteresis control |
|---|---|
| Legacy four-point | Absolute first-point hysteresis temperature. |
| Conventional single ramp | Absolute lower Fan Stop temperature. |
| Native additive | Main raw code and independent raw codes for each enabled vector (0–31). |
| Native coordinate | One shared raw code (0–31). |
| H2RAM G2/G3 and IT57xx | One shared raw code (0–15). |

For native curves, `auto_point1_temp_hyst` is the absolute Fan Stop
boundary corresponding to the same main code as `auto_hyst_raw`.
On cooling, native hysteresis can retain a previous step or segment
until the temperature drops further. H2RAM hysteresis can shift the
effective ramp or restart boundary. Do not treat every guard or
vector as having an independent hysteresis field.

The full-speed thresholds override the normal curve; the Fan Stop
threshold governs stopping at low temperature. Set the guard
temperatures explicitly for the cooling system. Separate SMM or
firmware thermal-event and Fan Stop policies are outside this sysfs
curve interface.

## Configuration and recovery

- Use only attributes present for the selected channel and read the
  values back after programming. Stage edits under an override where
  supported; hardware activation is not an atomic register update. Existing firmware settings outside a field's
  writable range can be read but cannot be restored through that field.
- If a write fails, stop programming and verify the current configuration
  and cooling. Restore the saved settings when possible. A write or
  transport error does not guarantee that recovery succeeded.
- Release a manual or full-speed override with `pwmN_enable=2`.
  Reapply desired automatic settings after firmware reset if necessary.
