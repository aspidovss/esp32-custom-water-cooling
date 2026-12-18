# ESP32 Custom Water Cooling · Standard 2.0.0

[Русская версия](README.ru.md) · [Wiring diagram](wiring.svg) · [Relay connections](wiring-relay.svg) · [Enclosure models](STL/)

This project aims to let you control any custom liquid cooling system from [Control Center](https://github.com/aspidovss/open-uniwill-cc) using an ESP32. The ESP32 receives commands over Bluetooth Low Energy (BLE) and drives the pump, radiator fans and enclosure fan. The reference build uses a 12 V pump and fans that support PWM on their power lines. Check your hardware before connecting a different cooling system.

**For the original Control Center, use the [Legacy branch](https://github.com/aspidovss/esp32-custom-water-cooling/tree/Legacy).** It emulates the XMG OASIS Mk1 profile. Compatibility with the original Windows application has not yet been confirmed on physical hardware.

| Choose a branch | Control Center profile | Bluetooth name | BLE access |
|---|---|---|---|
| [main](https://github.com/aspidovss/esp32-custom-water-cooling/tree/main) | [Open Uniwill Control Center](https://github.com/aspidovss/open-uniwill-cc) with native CWC support | `CWC1.0` | Device access key |
| [Legacy](https://github.com/aspidovss/esp32-custom-water-cooling/tree/Legacy) | Original Control Center or OUWCC with Mk1 support | `CoolingSystem LCT21001` | No key required |

### Project origins and AI disclosure

The protocol information used in this project was obtained by reverse engineering the original liquid cooling controller firmware. This is an independent project. Parts of this repository, including portions of the source code, were generated with AI. **All documentation was generated with AI.**

## Legacy 1.4.0

For the Mk1 profile, see the [Legacy installation guide](README-Legacy.md) and [pump wiring diagram](wiring-pump.svg). The Legacy firmware adds relay or MOSFET PWM selection and a configurable pump minimum. Use the [Legacy USB image](firmware/cooler-legacy.bin) for initial installation and the [Legacy OTA image](firmware/cooler-legacy-ota.bin) for updates within Legacy.

## What the controller does

- Switches the pump on and off through a relay. The pump runs at its supply voltage.
- Controls the radiator fans as a group. They start at the configured maximum for two seconds, then ramp to the selected duty over 1.5 seconds.
- Controls the enclosure fan with its own PWM range. The web interface and encoder work on both branches.
- Learns and replays 21 infrared remote buttons for lighting.
- Provides a local web interface, Wi-Fi setup, firmware updates, an OLED display and a rotary encoder.

> **Flow is unmeasured.** Standard 1.8.1 adds **Pump → Simulate confirmed circulation over BLE**. Enabled by default for compatibility, it reports simulated circulation while the pump is commanded on. Disable it to return “unmeasured” to BLE clients. The controller cannot detect a stalled pump, a blockage or a leak. Verify circulation independently before applying a heat load.

## Bluetooth key and reset menu · 1.5.2

On the home page choose **Show Bluetooth key** to see the key used by OUWCC. If a separate BLE key is configured, the page shows that key. The key is hidden again after 30 seconds or when you leave the tab.

Choose **Reset settings** in the menu to open the factory reset section. The reset requires typing RESET, erases stored settings and reboots the controller with outputs off. For web-login recovery alone, use the USB command RESET WEB described below.

## Enclosure temperature

Choose **Standard** for direct control, **Temperature sensor** for local automatic operation, or **Combined** to use the higher of the temperature demand and the latest web, encoder or OUCC request. In Combined mode Off clears the manual request while thermal control continues. The OLED shows the enclosure temperature, Bluetooth and Wi-Fi status. AP indicates access point mode and X indicates offline.

**Debug → GPIO assignments** lists all 13 signals. The wiring table shows factory defaults. The labels show live pins and the selectors show the next boot configuration. Load defaults or use active assignments to populate the form, then save. Each signal needs a unique pin. With the default layout D17 is free. Before restarting, stop the cooled equipment, power down the controller and match the wiring to the saved assignments. A factory reset restores the default pinout.

The DHT11 quick control in **Debug** applies a free DATA pin immediately when no wiring changes are pending and the 18–40 ms start pulse (default 25 ms). Each regular request checks LOW and release. Pull-up status reports configuration only. Response time is the HIGH pulse before the handshake.

Open **Debug** (/debug) to inspect DATA before the request, handshake, temperature, humidity and error counters since boot. The page reads cached results only. A timeout means a missing or incomplete signal. A checksum error means the received frame failed validation.

Connect a 3.3 V DHT11 module to GPIO14. **Cooling controls → Enclosure fan** shows the temperature every 2 seconds. Manual control is the default. To enable automatic control, enter two whole degrees from 0 to 50, with start below maximum, select **Temperature sensor** and save.

The fan starts at 30 °C and reaches the configured maximum at 45 °C by default. After startup, PWM varies linearly between the saved limits with a floor of 1% in auto mode. The fan stops below the start threshold minus 1 °C. Missing readings, including startup and emulation, select maximum duty in auto mode. The controller stores both thresholds and the mode. Switch back to manual before using direct fan commands. [OUWCC temperature telemetry](OUWCC-1.2.md#enclosure-temperature-in-standard-190)

## Radiator fan control · 2.0.0

Stop the radiator fans before selecting **Cooling → Radiator fans → Fan control**. The mode persists across restarts. The diagrams show the default wiring. Power down before rewiring.

| Mode | Power path | Control |
|---|---|---|
| Relay + MOSFET PWM (default) | 12 V → CH2 → MOSFET → fans | Relay power and adjustable PWM |
| Relay | 12 V → CH2 → fans | On/off only. MOSFET output stays low. |
| MOSFET PWM | 12 V → MOSFET → fans | Adjustable PWM. CH2 stays off. |

The default pins are D26 for CH2 and D27 for PWM. Both PWM modes use the saved limits, frequency and startup settings. In relay mode, a short encoder press on the radiator toggles power. Web commands are `fans mode relay`, `fans mode mosfet` and `fans mode relay-mosfet`. Read `fansMode` from `/api/status`.

## Fan PWM ranges · 1.5.0

On **Cooling controls**, open the **PWM range** block in **Radiator fans** or **Enclosure fan** to set Min and Max for that channel. Enter an integer Min from 0 to 100% and Max from 1 to 100%. A target of 0% leaves PWM at zero even when the channel is enabled. Equal values give a fixed speed whenever the fan is on. The defaults are 50–100% for the radiator and 40–100% for the enclosure. The firmware saves both limits and clamps the current target to the new range. The maximum applies during startup and OTA. Verify each fan starts reliably at the configured maximum and remains stable at the configured minimum. [OUWCC range protocol](OUWCC-1.2.md#fan-pwm-ranges-in-standard-150).

## Pump control · 1.8.1

The pump in either MOSFET mode, the radiator fans, and the enclosure fan each have independent **Startup timing** settings. Use the sliders or enter the time at maximum duty and the ramp-down time directly, from 0 to 10,000 ms each. The defaults are 2,000 ms and 1,500 ms. A zero value skips that stage. Settings persist and apply on the next start. The radiator and relay-plus-MOSFET pump retain a separate 50 ms relay settling delay.

**Pump PWM frequency** adjusts the GPIO16 PWM carrier from 100 to 30,000 Hz in either MOSFET mode. The default is 20,000 Hz. Stop the pump before saving a new frequency. Saved values are retained across updates and restarts.

The **Radiator fans** and **Enclosure fan** sections have independent PWM frequency settings for GPIO27 and GPIO23. Each accepts 100 to 20,000 Hz and defaults to 1,000 Hz. Turn off the corresponding fan output before saving. Both settings persist across restarts.

Updated OUWCC builds can also adjust the live pump duty with a manual slider or a separate temperature curve.

[Pump wiring diagram](wiring-pump.svg)

On the main web page, turn the pump off and choose **Relay**, **MOSFET PWM** or **Relay + MOSFET PWM** in the Pump section. Relay is the default on existing installations and uses GPIO25. In MOSFET mode, wire the PWM input to GPIO16 and connect the controller ground to the ESP32 ground. Use a single power path to the pump. In the individual modes, the unused output stays off. GPIO16 must be available on your ESP32 module. Check the [Espressif pin notes](https://documentation.espressif.com/esp32-wroom-32e_esp32-wroom-32ue_datasheet_en.pdf#page=12) if the module has PSRAM.

For **Relay + MOSFET PWM**, connect GPIO25 to relay IN1 and GPIO16 to MOSFET PWM/TRIG. Route PSU +12 V through relay COM and NO to MOSFET DC+. Connect PSU negative to MOSFET DC−, share the signal ground and wire the pump to OUT+ and OUT−. Select the combined mode only after wiring this series path. On start, the firmware closes the relay and waits 50 ms before enabling PWM. On stop, it zeros PWM and opens the relay.

The pump starts at the configured maximum for two seconds by default and ramps to the target over 1.5 seconds. The default range is 60–100%, with an initial target of 100%. At a 12 V supply, 60% duty corresponds to an average of about 7.2 V for ideal PWM. Set Min and Max in the Pump section. The web interface accepts 1–100% and the firmware clamps the target to the selected range. Existing saved settings are retained. Confirm that your pump supports PWM on its power input and verify stable circulation before lowering the setting. The displayed value is PWM duty and physical flow is unmeasured. The mode, range and target survive restarts. [OUWCC pump status protocol](OUWCC-1.2.md#pump-status-in-standard-140). Web, BLE and encoder on/off controls all use the selected output.

## Web interface · 1.3.0

Both pages have an EN / RU selector and a link to this repository. A cookie remembers the language for the current browser and device address. Changing the language reloads the page. A different IP address can have a different language preference.

Open **Settings & updates → Web access → Change username or password**. The first login is `admin` with the original Access key. Enter the current web password and choose a username (1–32 ASCII letters, digits, dots, underscores or hyphens). To keep your password, leave both new password fields blank. Otherwise enter the same new password twice (8–64 printable ASCII characters). After saving, sign in again. If the browser keeps sending the old credentials, open a private window.

The new login covers the entire HTTP interface, including OTA. The username and a salted password verifier persist across restarts. The BLE key, router password and access point key remain unchanged. The controller uses HTTP Basic authentication over unencrypted HTTP. Use a trusted network and a unique password. Firmware earlier than 1.3.0 ignores the new web credentials.

To recover access over USB, open the 115200 baud serial monitor and send `RESET WEB` followed by Enter. This restores `admin` and the original Access key without clearing Wi-Fi, BLE or IR settings. Opening the monitor can reset some boards, so remove the heat load first.

The Standard web templates live in [web/](web/). PlatformIO renders both languages into flash at build time using the `[[English||Russian]]` pairs. No external servers are needed to display the pages.

## Bluetooth troubleshooting and Wi-Fi setup · 1.2.0

Open **/settings → Bluetooth** to check advertising, connection, packet counts, dropped messages and authentication errors. Disconnect restarts discovery and clears counters. Reset also removes the optional BLE key and restores the original Access key for BLE. Neither operation restarts cooling or erases Wi-Fi or IR settings. Set a separate 16-character hexadecimal BLE key only on a trusted network. Web login and access point credentials remain unchanged. Legacy Mk1 cooling remains open.

Close other BLE clients before using the setup script. The scan command also works with older firmware. Network provisioning requires 1.2.0. The script prompts privately for the BLE key and network password. Keep the access point enabled until the router connection works.

~~~powershell
python -m pip install bleak cryptography
python .\cwc_wifi.py --scan
python .\cwc_wifi.py
~~~

Add --client-only to disable the access point after a successful connection. The [OUWCC developer guide](OUWCC-1.2.md) describes Windows rediscovery and the encrypted provisioning protocol.

## Install Standard 2.0.0

| Build | First installation | Web update |
|---|---|---|
| Standard hardware | [USB image](firmware/cooler-hardware.bin) | [OTA image](firmware/cooler-hardware-ota.bin) |
| Emulation | [USB image](firmware/cooler-emulation.bin) | [OTA image](firmware/cooler-emulation-ota.bin) |

> **Legacy accepts BLE commands without a key.** Anyone nearby with a compatible BLE client can stop or start the pump and radiator fans. Use this profile only in a controlled environment. The web interface still requires the access key.

Emulation runs real Wi-Fi, BLE and web services on the ESP32 while simulating the pump, fans and IR commands. Use `esp32-emulation` instead of `esp32dev` in the build and upload commands to try it.

### Build and flash over USB

Use a classic ESP32 DevKit/WROOM with 4 MB of flash. Install PlatformIO with the Espressif 32 platform. Run each command separately in PowerShell.

```powershell
git clone --branch main https://github.com/aspidovss/esp32-custom-water-cooling.git
Set-Location esp32-custom-water-cooling
$pio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
```

**Upgrading from CWC 1.0 with a single application partition?** Migrate to Standard 2.0.0 over USB first. The migration script backs up the old flash and moves the access key and IR records to the new storage location. Use the PlatformIO Python environment from the project root and replace `COM3` with your port. Skip this step on a blank board or a board already using the dual-slot layout.

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" .\migrate_usb.py COM3 hardware
```

After any required migration, select one environment. The example builds Standard. For emulation use `$build = "esp32-emulation"`.

```powershell
$build = "esp32dev"
& $pio run -e $build
& $pio run -e $build -t upload --upload-port COM3
& $pio device monitor --port COM3 --baud 115200
```

If you prefer the prebuilt USB image, flash it at offset `0x0` with an ESP32 flashing tool. Switching between Standard and Legacy requires USB. Avoid a full flash erase if you want to retain settings on the same partition layout.

### Connect

1. Keep the system free of heat load during setup. An ordinary reset turns the outputs off. Open the serial monitor at 115200 baud and press EN to see the access key. Keep it private.
2. Connect to `Cooler-XXXXXX` using that key. Open [the local web interface](http://192.168.4.1/) and sign in as `admin` with the same key. English is the default. Choose RU for Russian.
3. Open [settings](http://192.168.4.1/settings) to select a 2.4 GHz network. The ESP32 keeps the previous profile if the new connection fails within 25 seconds. Hold the encoder button for 10 seconds to restore the access point on hardware builds.
4. Choose the matching Bluetooth profile.
   - **Standard** — Select **CWC1.0** in a version of Open Uniwill Control Center that supports the native CWC profile. Enter the configured BLE key or the 16-character access key from the serial monitor.

### Standard BLE connection check

With Python 3.10 or later, close other BLE clients and run the following commands. The probe asks for the access key and reads status without changing outputs.

```powershell
python -m pip install bleak
python .\cwc_probe.py
```

Use `--wifi off` to disable Wi-Fi while keeping BLE available, `--wifi ap` to restore access point mode or `--wifi client` to use only the saved network.

### Web updates

Use the matching **OTA** file on `/settings` after the first USB installation. During upload, the controller runs the pump and fan groups at their configured maxima. Fill the loop first and allow for a cooling interruption during reboot. Use a trusted network and trusted firmware files. The web interface uses HTTP and the image check does not authenticate the publisher.

## OLED and encoder

The SSD1306 shows the active IP, current BLE key and uptime in the top zone. The fan animation follows applied PWM and the drop animation follows the commanded pump state. The display has no speed or flow sensor feedback.

Turn the encoder to select one of the three zones. Click the top zone to enter **SETTINGS**. Click **LAYOUT H / V1 / V2** to cycle between landscape and the two portrait rotations. **FAN RAD / CASE** selects the fan shown and controlled on the screen. Both choices survive a restart. Change the orientation remotely in **Settings → OLED**.

Click the fan or PWM pump zone to adjust its target in 5-point steps within the configured range. Click again to exit. Hold the button for at least 650 ms and release to toggle the selected output. In relay-only pump mode a click toggles the pump. A continuous 10-second hold restores network access. Display colors follow the fixed physical bands of the OLED panel.

## Reference wiring

[Full diagram](wiring.svg) · [Relay diagram](wiring-relay.svg) · [Pin and polarity settings](include/config.h)

| ESP32 GPIO | Connection |
|---|---|
| 25 / 26 | Pump relay IN1 / radiator relay IN2, active low |
| 27 / 23 | Radiator / enclosure MOSFET PWM inputs, 1 kHz by default |
| 14 | Enclosure DHT11 DATA (D14/S). Connect VCC to 3V3 and GND to common ground on a 3.3 V compatible module. |
| 32 / 33 | IR receiver OUT / transmitter DAT |
| 21 / 22 | SSD1306 OLED SDA / SCL, 128 × 64, address `0x3C` |
| 18 / 19 / 13 | Encoder A / B / push button |

Use drivers compatible with 3.3 V GPIO. Keep 5 V and 12 V off the ESP32 signal pins. Check relay polarity and minimum stable fan speed before leaving the controller unattended.

## Further reading

The detailed [Russian hardware guide](README.ru.md), [USB migration notes](UPGRADE-1.1.md) and [Standard BLE specification](CWC1.0.md) are included in this repository. The Standard BLE commands and `cwc_probe.py` apply only to the native CWC profile.

## License

This project is released under the [MIT License](LICENSE).
