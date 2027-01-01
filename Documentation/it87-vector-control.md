# Automatic fan curve attributes

The it87 driver exposes the controller's hardware fan curve through
`pwmN_auto_*` attributes in its hwmon directory. The hardware evaluates the
curve without a userspace fan-control process.

For controller selection, mode changes and practical examples, see
[Fan control programming guide](it87-fan-control.md).

## Supported engines

| Engine | Devices / firmware | Extra vectors | Slope range |
|---|---|---:|---:|
| Native additive | IT8686, IT8688 rev 0/1 | 3 | 0–127 |
| Native coordinate | IT8688 rev 2+, IT8689, IT8696, IT8698 | 9 | 0–2047 |
| H2RAM G2 | IT8792/IT8795, 00.01/00.03/00.04 | 3 | 0–127 |
| H2RAM G3 | IT8792/IT8795/IT87952, 01.00; IT57xx v1/v2 | 9 | 0–2047 |

Native vector controls require a recognized Gigabyte platform. Up to six PWM
channels are supported on either native engine, subject to hardware and
board configuration. H2RAM G3 has up to three base channels; detected IT57xx
extensions add up to two (v1) or four (v2) on the same hwmon device.
Version 2 is limited to two extension channels through ECIO. The board
configuration determines the exposed channels.

The conventional single-ramp engine also uses the common main fields (no
additional vectors). Attributes for unsupported fields and channels are absent.
Legacy four-point controls and H2RAM G1 are described in the
[programming guide](it87-fan-control.md).

## Main curve

N is the one-based PWM channel number. The following attributes are
readable and writable where present.

| Attribute | Function |
|---|---|
| `pwmN_auto_channels_temp` | hwmon temperature channel bitmask. Read-only for native additive engines (union of active sources). |
| `pwmN_auto_source` | Main temperature source (one-based hardware selector). |
| `pwmN_auto_point1_temp` | Fan Stop temperature. |
| `pwmN_auto_point2_temp` | Main ramp start temperature. |
| `pwmN_auto_point3_temp` | Full-speed temperature for the main source. |
| `pwmN_auto_start` | Main ramp start PWM, 0–255. |
| `pwmN_auto_slope` | Main unsigned Q3 slope. |
| `pwmN_auto_hyst_raw` | Main/shared hysteresis code, native 0–31, H2RAM 0–15. |
| `pwmN_auto_point1_temp_hyst` | Native only: absolute lower Fan Stop boundary. |
| `pwmN_auto_vector_full_temp` | Native additive only: full-speed threshold for enabled vector 3. |

Temperatures are in millidegrees Celsius, rounded to whole degrees.
The write range is −128000 to 127000 for native main trip points and
0 to 127000 for H2RAM or additional vector thresholds. Existing unsigned
threshold bytes may read above the writable range.

The native absolute Fan Stop hysteresis attribute is an alias of the raw
main hysteresis field. Its value is the off threshold minus the raw code
in degrees Celsius; writes accept −128000 to 127000 m°C and clamp
the difference to 0–31.

## Additional vectors

V is the one-based vector number. A dash means the attribute is absent.

| Attribute | Native additive | Native coordinate | G2 | G3 / IT57xx |
|---|:---:|:---:|:---:|:---:|
| `pwmN_auto_vectorV_temp` | Yes | Yes | Yes | Yes |
| `pwmN_auto_vectorV_slope` | Yes | Yes | Yes | Yes |
| `pwmN_auto_vectorV_slope_negative` | Yes | Yes | Yes | Yes |
| `pwmN_auto_vectorV_enable` | Yes | Yes | — | — |
| `pwmN_auto_vectorV_pwm` | — | Yes | — | Yes |
| `pwmN_auto_vectorV_channels_temp` | Yes | — | — | — |
| `pwmN_auto_vectorV_hyst_raw` | Yes | — | — | — |

The unsigned slope magnitude is Q3: divide by 8 to obtain PWM counts per
degree Celsius. For example, 8 means one count/°C, and 32 means four
counts/°C. The separate sign is 0 for positive or 1 for negative.
Vector anchors use 0–255 PWM counts, enable uses 0 or 1, and native
per-vector hysteresis uses a raw code of 0–31.

Native additive vectors and G2 add signed ramp contributions. Native
coordinate vectors and G3 provide independent PWM anchors and slopes.
Use the appropriate curve construction for each engine.

Native vector enable is independent of slope. G2 has no enable bit; a
zero magnitude removes the slope contribution. G3 has no enable bit;
keep unused coordinates above a safe full-speed threshold, accounting
for hysteresis. No particular temperature disables a G3 coordinate.

## Temperature selectors

| Engine | Writable selection |
|---|---|
| Native main source | 1–7, subject to the chip and available sources. |
| Native additive vector source | 1–6, subject to the available sources. |
| H2RAM main source | 1–9, corresponding to firmware's aggregate physical temperature mirrors. |

The raw selector is available as `pwmN_auto_source`. Native physical
inputs 1–6 must be enabled. H2RAM selectors refer to the firmware's
aggregate temperature mirrors, not the existing local EC temperature
indices. These mirrors are exposed on the H2RAM hwmon device as
`temp7_input` through `temp15_input` with generic SmartFan source labels.
Consult the motherboard sensor mapping for physical names.

The standard `pwmN_auto_channels_temp` attribute uses bit N−1 for
`tempN_input`. For example, native source 3 maps to the value 4;
H2RAM source 3 maps to `temp9_input`, value 256. Only a single set bit
can be written on single-source engines. Native additive engines report
the union of the main and enabled vector sources; program them with
`auto_source` and the existing per-vector `channels_temp` selectors.
A raw source without a corresponding hwmon temperature channel returns
`ENODATA` from the mask attribute. It can still be read via the raw
selector.

**ABI change:** Older versions of this out-of-tree driver accepted
one-based selector values in `auto_channels_temp`. Do not reuse those
numeric writes; use the new `auto_source` attribute or the hwmon mask.
Selection of an unavailable H2RAM mirror (127 or the high bit set)
returns `ENODATA`. Values outside the selector range return `EINVAL`.

Existing H2RAM firmware source codes can be read even when not selectable
through this interface. Software temperature injection is not exposed.

## Access and ownership

Automatic curve attributes remain writable in mode 2, with the existing
checked field-at-a-time programming behavior. To configure a complete
curve without changing live automatic registers, first explicitly select
`pwmN_enable=0` (full speed) or `pwmN_enable=1` (manual).

While the driver owns an override, writes to curve attributes stage
changes in a pending image. Reads report the pending automatic
configuration; `pwmN` still describes the override. The original
takeover snapshot remains unchanged.

Writing mode 2 validates the pending main trip points and selectable
sources, then programs the candidate curve. No pending edits means
the previous exact snapshot restoration behavior is retained.
Writing 0 to `pwmN_auto_curve_pending` discards uncommitted edits
without modifying the live override. Suspend restores the original
configuration and preserves drafts; driver removal discards drafts.

Neither automatic field writes nor hardware activation are atomic.
On native engines the staged activation holds full manual duty while
rewriting thresholds/slopes and restores enables and Start PWM in
order. On H2RAM, the private source remains selected until the
candidate vector bytes have been written. Activation may have a
temporary duty transition; hardware timing and rollback require
validation on each supported engine. Stop on I/O error, verify cooling
and retain the override until recovery succeeds.

The exposed Fan Stop field is part of the autonomous hardware curve.
Separate firmware/SMM Fan Stop policies and thermal events are not
controlled by these attributes.


## Coordinate editor (experimental)

The separate coordinate editor translates a nondecreasing single-source
temperature/PWM curve into engine-specific hardware fields. It does not
change the meaning of the existing `auto_point1/2/3_temp` trip points
or the raw vector attributes.

| Attribute | Meaning |
|---|---|
| `pwmN_auto_curve_max_points` | Maximum supported coordinate count (read-only). |
| `pwmN_auto_curve_count` | Draft count, 0 to discard the coordinate draft, or 2 through the reported maximum to begin a new draft. |
| `pwmN_auto_curve_pointK_temp` | Temperature in m°C, 0–127000, rounded to whole degrees. |
| `pwmN_auto_curve_pointK_pwm` | PWM counts, 0–255. |
| `pwmN_auto_curve_pending` | 1 if any edits are pending; write 0 to discard all raw and coordinate edits. |

The editor is available on the conventional single ramp (2 points),
native additive (3), H2RAM G2 (4), native coordinate and G3/IT57xx
(10). A two-point single ramp must end at the existing full-speed
threshold with PWM 255. Native additive vector 3 is reserved for its
independent full-speed guard; the compiler removes its slope contribution
but preserves its enable, source and guard threshold.

Explicitly enter mode 0 or 1 first, set the count, set every point's
temperature and PWM, and then select mode 2. Coordinates must be strictly
increasing in temperature and nondecreasing in PWM. Set Fan Stop,
hysteresis, source and the full-speed guards separately via the existing
attributes. Points must lie between Fan Stop and the full-speed guard.
The final point holds its duty until full-speed override (except the
single-ramp case, where the guard is the final point).
The compiler calculates Q3 slopes, signed changes for additive engines,
coordinate anchors and enable bits. It rejects out-of-range slopes or
nominal rounding errors greater than one PWM count. This describes
settled behavior, not exact measured duty at hysteresis/comparator
boundaries. G3 unused coordinates are parked above the full-speed
guard plus hysteresis; configurations without room to park them are
rejected. Native additive ramp vectors use the main source and zero
per-vector hysteresis; native main/shared hysteresis is retained.

Coordinate draft attributes report `ENODATA` for unset points; count and
pending reset to zero after successful activation. Read back the
resulting raw vector fields to inspect the actual active configuration.
Applications should retain their desired point list. Pending raw
guard/source edits and coordinate drafts can be intermixed; the compiler
replaces the normal ramp/extra vector fields when mode 2 is requested.
A malformed or unrepresentable draft returns an error without applying
the candidate. This editor is a driver-specific extension, not an
alternate interpretation of hwmon's existing trip-point names.

Example on a coordinate or additive vector engine (use a suitable
noncritical fan with valid source and cooling requirements):

```sh
pwm _enable 0
pwm _auto_source "$SRC"
pwm _auto_point1_temp 0
pwm _auto_point3_temp 65000
pwm _auto_hyst_raw 0
pwm _auto_curve_count 3
pwm _auto_curve_point1_temp 30000
pwm _auto_curve_point1_pwm 100
pwm _auto_curve_point2_temp 40000
pwm _auto_curve_point2_pwm 140
pwm _auto_curve_point3_temp 50000
pwm _auto_curve_point3_pwm 160
pwm _enable 2
```

Use the `pwm` shell helper and device selection described in the
[programming guide](it87-fan-control.md). The example is explanatory;
qualify each engine on hardware before using the experimental editor
for critical cooling.
