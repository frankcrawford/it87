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

Attributes for unsupported engines, fields and channels are absent.
Conventional automatic controls and H2RAM G1 are described in the
[programming guide](it87-fan-control.md).

## Main curve

N is the one-based PWM channel number. The following attributes are
readable and writable where present.

| Attribute | Function |
|---|---|
| `pwmN_auto_channels_temp` | Main temperature source (one-based selector, not a bitmask). |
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

Native physical inputs 1–6 must be enabled. H2RAM selectors refer to
aggregate firmware temperature mirrors, not the secondary hwmon device's
local temperature indices. Consult the motherboard sensor mapping.
Selection of an unavailable H2RAM mirror (127 or the high bit set)
returns `ENODATA`. Values outside the selector range return `EINVAL`.

Existing H2RAM firmware source codes can be read even when not selectable
through this interface. Software temperature injection is not exposed.

## Access and ownership

Curve writes require `pwmN_enable=2`, an active automatic engine and no
driver-owned manual/full-speed override. During an override, curve
attributes describe the automatic configuration rather than the
temporary manual or full-speed settings. See the programming guide
for [PWM readback semantics](it87-fan-control.md#common-controls).

Each write updates one field, preserves unrelated register bits and
checks readback. There is no atomic whole-curve update. Read the existing
settings, establish a safe full-speed threshold and disable or park
existing vectors before changing the main curve. Enable native vectors
last. Changing the threshold of an enabled native additive vector
temporarily holds full PWM while the driver updates and re-enables that
vector. On write failure, the driver attempts recovery;
verify the configuration and cooling before continuing. Common errors
are `EINVAL` (invalid value), `EBUSY` (override or inactive engine),
`ENODATA` (unavailable temperature source), and `EIO` (I/O failure).

The exposed Fan Stop field is part of the autonomous hardware curve.
Separate firmware/SMM Fan Stop policies and thermal events are not
controlled by these attributes.
