# ASUS boards with an IT8655E or IT8665E

Labels and voltage factors for sockets AM4 (A320 to X470) and TR4 (X399). Boards with the same inputs share a file.

The names and factors are the ones each board's own BIOS uses on its hardware monitor page. They were read from the BIOS files, not measured on the boards. `sudo dmidecode -s baseboard-product-name` prints the name of your board.

## Install

```bash
sudo cp A320M-C.conf /etc/sensors.d/asus-it8665.conf    # the file for your board, see below
sensors
```

## Which file

| Board | File | On the embedded controller |
|---|---|---|
| A320M-C | [A320M-C.conf](A320M-C.conf) |  |
| B350M-DRAGON | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| B450M-DRAGON | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| CROSSHAIR VI HERO | [CROSSHAIR-VI-HERO.conf](CROSSHAIR-VI-HERO.conf) | CPU Optional Fan, PCH, T Sensor 1, VRM |
| CSM PRO-A3 | [A320M-C.conf](A320M-C.conf) |  |
| EX-A320M-GAMING | [EX-A320M-GAMING.conf](EX-A320M-GAMING.conf) |  |
| PRIME A320I-K | [PRIME-A320I-K.conf](PRIME-A320I-K.conf) |  |
| PRIME A320M-A | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME A320M-C R2.0 | [A320M-C.conf](A320M-C.conf) |  |
| PRIME A320M-E | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME A320M-F | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME A320M-K | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME A320M-K/BR | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME A320M-R | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME B350-PLUS | [A320M-C.conf](A320M-C.conf) or [ASUS-PRIME-B350-PLUS.conf](../ASUS-PRIME-B350-PLUS.conf) |  |
| PRIME B350M-A | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME B350M-E | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME B350M-K | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME B450-PLUS | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) or [ASUS_PRIME_B450-PLUS.conf](../ASUS_PRIME_B450-PLUS.conf) |  |
| PRIME B450M-A | [A320M-C.conf](A320M-C.conf) |  |
| PRIME B450M-A II | [A320M-C.conf](A320M-C.conf) |  |
| PRIME B450M-GAMING II | [A320M-C.conf](A320M-C.conf) |  |
| PRIME B450M-GAMING/BR | [A320M-C.conf](A320M-C.conf) |  |
| PRIME B450M-K | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME B450M-K II | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| PRIME X370-A | [A320M-C.conf](A320M-C.conf) |  |
| PRIME X370-PRO | [PRIME-X370-PRO.conf](PRIME-X370-PRO.conf) | CPU Optional Fan, PCH, T_Sensor |
| PRIME X399-A | [PRIME-X399-A.conf](PRIME-X399-A.conf) | CPU Optional Fan, PCH, T_Sensor, VRM |
| PRIME X470-PRO | [PRIME-X470-PRO.conf](PRIME-X470-PRO.conf) | CPU Optional Fan, PCH, T_Sensor |
| PRO A320M-R WI-FI | [B350M-DRAGON.conf](B350M-DRAGON.conf) |  |
| ROG CROSSHAIR VI EXTREME | [ROG-CROSSHAIR-VI-EXTREME.conf](ROG-CROSSHAIR-VI-EXTREME.conf) | CPU Optional Fan, PCH, T Sensor 1, VRM |
| ROG CROSSHAIR VI HERO (WI-FI AC) | [CROSSHAIR-VI-HERO.conf](CROSSHAIR-VI-HERO.conf) | CPU Optional Fan, PCH, T Sensor 1, VRM |
| ROG CROSSHAIR VII HERO | [ROG-CROSSHAIR-VII-HERO.conf](ROG-CROSSHAIR-VII-HERO.conf) | CPU Core, CPU Optional Fan, PCH, T Sensor 1 |
| ROG CROSSHAIR VII HERO (WI-FI) | [ROG-CROSSHAIR-VII-HERO.conf](ROG-CROSSHAIR-VII-HERO.conf) | CPU Core, CPU Optional Fan, PCH, T Sensor 1 |
| ROG STRIX B350-F GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) | CPU Optional Fan, PCH, T_Sensor |
| ROG STRIX B350-I GAMING | [ROG-STRIX-B350-I-GAMING.conf](ROG-STRIX-B350-I-GAMING.conf) | PCH, T_Sensor |
| ROG STRIX B450-E GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) | CPU Optional Fan, PCH, T_Sensor, VDDP |
| ROG STRIX B450-F GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) | CPU Optional Fan, PCH, T_Sensor, VDDP |
| ROG STRIX B450-F GAMING II | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) | CPU Optional Fan, PCH, T_Sensor, VDDP |
| ROG STRIX B450-I GAMING | [ROG-STRIX-B450-I-GAMING.conf](ROG-STRIX-B450-I-GAMING.conf) | CPU 1.80V, CPU Core, PCH, T_Sensor, VDDP |
| ROG STRIX X370-F GAMING | [PRIME-X399-A.conf](PRIME-X399-A.conf) | CPU Optional Fan, PCH, T_Sensor |
| ROG STRIX X370-I GAMING | [ROG-STRIX-B350-I-GAMING.conf](ROG-STRIX-B350-I-GAMING.conf) | PCH, T_Sensor |
| ROG STRIX X399-E GAMING | [PRIME-X399-A.conf](PRIME-X399-A.conf) | CPU Optional Fan, PCH, T_Sensor, VRM |
| ROG STRIX X470-F GAMING | [PRIME-X470-PRO.conf](PRIME-X470-PRO.conf) | CPU Optional Fan, PCH, T_Sensor |
| ROG STRIX X470-I GAMING | [ROG-STRIX-B450-I-GAMING.conf](ROG-STRIX-B450-I-GAMING.conf) | CPU 1.80V, CPU Core, PCH, T_Sensor, VDDP |
| ROG ZENITH EXTREME | [ROG-ZENITH-EXTREME.conf](ROG-ZENITH-EXTREME.conf) | CPU Optional Fan, PCH, T_Sensor1, VRM |
| ROG ZENITH EXTREME ALPHA | [ROG-ZENITH-EXTREME-ALPHA.conf](ROG-ZENITH-EXTREME-ALPHA.conf) | CPU Optional Fan, EXT_Sensor2, EXT_Sensor3, Extension Fan 1, Extension Fan 2, Extension Fan 3, Extension Fan 4, Extension Fan 5, Extension Fan 6, HS Fan, PCH, PSU Fan, T_Sensor1, VRM |
| TUF B350M-PLUS GAMING | [A320M-C.conf](A320M-C.conf) |  |
| TUF B450-PLUS GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) |  |
| TUF B450-PRO GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) |  |
| TUF B450M-PLUS GAMING | [A320M-C.conf](A320M-C.conf) |  |
| TUF B450M-PRO GAMING | [A320M-C.conf](A320M-C.conf) |  |
| TUF GAMING B450-PLUS II | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) |  |
| TUF GAMING B450M-PLUS II | [A320M-C.conf](A320M-C.conf) |  |
| TUF GAMING B450M-PRO II | [A320M-C.conf](A320M-C.conf) |  |
| TUF GAMING B450M-PRO S | [PRIME-A320I-K.conf](PRIME-A320I-K.conf) |  |
| TUF X470-PLUS GAMING | [ROG-STRIX-B350-F-GAMING.conf](ROG-STRIX-B350-F-GAMING.conf) |  |

The BIOS reads the sensors in the last column from the embedded controller or another chip, so `it87` can't show them. Two drivers in the kernel can: [asus_wmi_sensors](https://docs.kernel.org/hwmon/asus_wmi_sensors.html) for 15 of these boards and [asus_ec_sensors](https://docs.kernel.org/hwmon/asus_ec_sensors.html) for three. Read the known issues of the first one before you use it.
