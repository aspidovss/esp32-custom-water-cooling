# OUWCC developer guide · CWC Standard 2.0.0

Standard 2.0.0 defaults to D14/S for DHT11. Debug supports remapping all 13 signals. Pin assignments are local to the controller and do not change BLE channel identities. The version reply is `FE 48 01 02 00 00 FF EF`. Use the same temperature packet format as 1.9.0.

## Radiator drive mode · Standard 2.0.0

After authentication, query `FE 4F 00 00 00 00 00 EF`. Response `FE 4F 01 mode relay pwm 00 EF` reports mode 0 (relay), 1 (MOSFET) or 2 (relay + MOSFET, default). The last two flags describe which outputs are used. Query again after Web changes. Older firmware can use the default profile.

In mode 0, hide the PWM slider and use the enable bit of command 0x1B. Send 0 for the unused duty byte. In 0x43, bit 2 of byte 2 indicates power. Bytes 3 and 4 show logical 0 or 100, independent of stored PWM limits. This is commanded power, not a tachometer reading. Modes 1 and 2 use the existing PWM protocol.

## Enclosure temperature in Standard 1.9.0

After login, check the firmware version in `0x48` (1.9.0 replies `FE 48 01 01 09 00 FF EF`). For 1.9.0 or later send `FE 4E 00 00 00 00 00 EF`. Process the reply and subsequent change notifications identically. Query again after reconnecting.

`FE 4E flags tempLo tempHi startC fullC EF`

- Bit 0 indicates a valid DHT11 sample. Decode unsigned little-endian tenths of a degree Celsius. When invalid or 0xFFFF, display “Unavailable”. A valid zero is 0 °C. Clear cached readings on disconnect.
- Decode mode as `(flags >> 1) & 3`. Standard (0) accepts direct commands. Sensor (1) disables manual controls and rejects 0x40 with `FE 7F 40 08 00 00 00 EF`. Refresh 0x4E on that error. Combined (2) accepts 0x40 and uses the higher demand. Off clears the manual request only. In combined mode 0x43 reports the effective target and applied PWM. Keep the requested value separate to avoid feeding thermal demand back into 0x40. Missing readings select maximum duty in both sensor modes.
- Bytes 5 and 6 are whole-degree start and maximum thresholds. Configure them in Cooling controls → Enclosure fan. The ESP32 samples every 2 seconds and sends changes only. In auto mode missing readings select the configured maximum.

Example `FE 4E 03 5E 01 1E 2D EF` reports 35.0 °C, automatic control, 30 °C start and 45 °C maximum. `FE 4E 02 FF FF 1E 2D EF` means automatic control with no valid reading.

This guide covers Windows rediscovery, BLE session recovery and encrypted Wi-Fi provisioning. It supplements the [CWC protocol reference](CWC1.0.md). All documentation was generated with AI. The controller protocol was developed using information obtained by reverse engineering the original firmware.

## Standard 1.8.0 integration checklist

1. After each successful login, send `FE 48 00 00 00 00 00 EF`. Standard 1.8.0 replies `FE 48 01 01 08 00 FF EF` (protocol 1, firmware 1.8.0, capabilities 0xFF). Keep the existing 1.7.0 gate for pump PWM writes.
2. Query `0x4C` for fan limits, `0x43` for fan targets and applied duty, and `0x4B` for pump mode, limits and duty. Accept notifications in any order. Refresh the sliders and curve limits on range changes without sending a write back.
3. Link the client to the controller root (`http://<IPv4>/`, address from `0x47`) for **Cooling controls**. Each output has its own frequency and startup settings. Fan limits are now in the corresponding fan section. Frequency changes require that output to be off. Pump PWM settings require a MOSFET mode.
4. Treat frequency and startup durations as web-only settings. BLE exposes no per-channel frequency or timing command. The last two payload bytes in `0x42` still report the compiled defaults (20 and 15 in 100 ms units), even after edits. Use telemetry to show applied duty during startup. Keep the requested target separate.

| Output | Frequency range | Default | Target / applied duty in reply (zero-based bytes) |
|---|---|---|---|
| Radiator fans | 100–20,000 Hz | 1,000 Hz | `0x43` bytes 3 / 4 |
| Enclosure fan | 100–20,000 Hz | 1,000 Hz | `0x43` bytes 5 / 6 |
| PWM pump | 100–30,000 Hz | 20,000 Hz | `0x4B` bytes 5 / 6 |

Each channel saves its own hold and ramp-down times (0–10,000 ms each, defaults 2,000 and 1,500 ms). Changes apply on the next start. Allow 50 ms for relay settling on the radiator and combined pump outputs. Saved frequencies survive upgrades.

### Acceptance checks

- Set radiator limits to 20–80% and enclosure limits to 0–100%. Expect `FE 4C 01 14 50 00 64 EF`. Send `FE 1B 01 3C 00 00 00 EF` and check that byte 3 of `0x43` is 60 decimal. Verify both ranges again after reconnecting.
- Set one channel to 5,000 ms hold and 10,000 ms ramp. Start it with a nonzero target below maximum. Verify applied duty approaches the target while the target stays fixed. Check that the other channels retain their own timings.
- In relay-only pump mode, hide PWM controls. In either ready MOSFET mode, verify that `0x4D` changes the target independently of `0x1C` power control.

## Reproduce the Windows issue before changing the client

After a user removed CWC1.0, Windows still received its advertisements. A direct Bleak connection returned "MCU F/W Version: 1.1" on the sw request. A single eight-second discovery immediately after disconnect returned no match. A later scan saw the same board. The OUWCC service log also recorded both unnamed events and CWC1.0. This does not establish a Windows cache or firmware failure. Check discovery, daemon state, API results and UI filtering separately.

1. Disconnect the app and pause automatic reconnection. Do not stop a cooling profile under thermal load. Use one client at a time.
2. Run python cwc_wifi.py --scan from this repository. This passive check of the application state uses active BLE scanning and never opens a GATT connection. No Windows pairing or access key is needed for scanning.
3. Compare the output with the scanner entries in %ProgramData%\UWCC\log\uwccd.log, the daemon scan_result and the list in the UI. Record elapsed time, last four address characters, name, model, RSSI and the number of results in each layer. Do not log full addresses, passwords, keys, payloads or credentials.
4. On firmware 1.2.0, open /settings and check Bluetooth. A connected single-client board may no longer advertise. Use the disconnect button to release it. Reset also removes a custom BLE key. Neither action removes credentials stored on Windows.

## Changes in open-uniwill-cc

### uwccd/watercooler.py

- In disconnect(forget=True), invalidate the active connection generation, cancel outstanding reconnect/scan work, disable automatic reconnection and release GATT in a finally block. Clear the saved name, address, CWC credential, stale errors and selection. Existing code already clears some of these fields. A credential-store error must not leave the link open. Ignore callbacks belonging to an older generation.
- Never use cfg.enabled, saved addresses or paired devices to filter an explicit user scan. Clear any UI exclusion for a forgotten address. Keep the removed device eligible for immediate selection. A manual scan should bypass reconnect backoff.
- Replace a single eight-second snapshot in the Bleak adapter with an active detection callback. Merge observations by normalized address, retaining the last recognized nonempty name across anonymous packets. Try model_of on adv.local_name and dev.name independently. Prioritize a current recognized advertisement over a cached OS name. Match CWC1.0, LCT21001 and LCT22002. Service UUID 6e400001-b5a3-f393-e0a9-e50e24dcca9e is shared and does not identify a model.
- Publish recognized results as they arrive. If no target appears, run a second ten-second window. Keep both windows within the existing 30-second scan RPC timeout. Cancel older workers before starting a new scan. Keep the latest BLEDevice briefly and pass it directly to BleakClient on selection, avoiding an immediate redundant find_device_by_address. Expire it on failure and rediscover once.
- Distinguish an unavailable adapter, no match, GATT connect timeout, missing service, missing sw reply and authentication failure. Clear a stale error after a successful scan. An invalid key must offer a new login and must not hide the device. Never apply pump, fan or light settings on a scan-only connection.
- After flashing across profiles, the address may stay unchanged. Choose the most recently discovered model. Do not infer the CWC profile from a stale saved key. Preserve normal Mk1/Mk2 behavior and keep legacy cooling commands independent from provisioning.

### uwccd/cwc.py, API and settings UI

Keep the existing A0/A1 login. Use the optional BLE-specific key when configured, otherwise the original 16-character Access key. The key is ASCII, case sensitive. On reset remove the stale saved credential and prompt again. Firmware 1.2 uses the short sw reply "MCU F/W Version: 1.2". Read 48 for the full Standard version. FE 48 01 01 02 00 3F EF includes capability bit 5 (0x20). Older versions retain mode controls without credential upload.

Add a Wi-Fi form with SSID, masked password, explicit open-network choice and a Keep access point switch. Show connecting, saved, previous settings restored and unknown after timeout separately. Use the existing authenticated local API and serialize writes with the session lock. Keep passwords out of URLs, logs, configuration files and UI state snapshots. Do not persist the Wi-Fi password on the PC. Pause polling during the transaction, resume afterwards and reread 46, 47 and 49. Mode 0 remains available through the existing 46 command on Standard.

Only offer this setup workflow for the CWC1.0 Standard profile. Do not send CWC commands to devices advertising an OEM model name.

## Wire protocol for network setup

Reference implementation [cwc_wifi.py](cwc_wifi.py), functions encode_profile and provision. Use the existing Nordic UART characteristics, writes with response and notifications. Dispatch B0 and B3 before the FE parser and text decoder. One transaction at a time. These messages have no FE/EF framing. All opcode examples are hexadecimal. All lengths are in bytes.

1. Write B0. Expect B0 followed by a fresh 12-byte device nonce. Start the transfer only after collecting the form values. A new B0 or disconnection invalidates the previous transaction. Finish the upload within 15 seconds.
2. Generate a fresh random 16-byte client salt. Derive a 32-byte AES key with HMAC-SHA256 using the ASCII BLE key as the HMAC key and the salt as the message. Do not reuse the login tag. Plaintext is mode byte (1 client, 2 client and access point), SSID byte length, SSID UTF-8 bytes (1–32), then password UTF-8 bytes (0 or 8–63). Reject NULs.
3. Encrypt with AES-256-GCM using the device nonce and ASCII associated data CWC-WIFI-1. The transfer body is salt, ciphertext and the 16-byte authentication tag, in that order. Total length 35–129 bytes. This protects the credential payload. BLE discovery, acknowledgements and other commands are not encrypted by this extension.
4. Write B1, one-byte zero-based offset and 1–18 bytes of body per packet. Wait for B3 00 nextOffset after each fragment. Reject gaps and duplicate acknowledgements. On error restart with a fresh B0 and salt.
5. Write B2 once. B3 01 00 means testing, not saved. Wait up to 35 seconds for B3 05 mode ip0 ip1 ip2 ip3 on success or B3 06 mode ip0 ip1 ip2 ip3 on failure. The firmware saves the profile only after getting an address. The previous mode can be OFF. If the connection drops after B2, check status before retrying.
6. B3 02 00 means malformed or expired, B3 03 00 means authentication failure, B3 04 00 means busy or storage unavailable. Do not retry a rejected key automatically. Unrelated asynchronous notifications may arrive between replies.

## Acceptance checks

- Repeat connect, forget, immediate scan, reconnect ten times on Windows. Include a second client holding GATT, an empty first scan, anonymous advertisements, a stale Windows name, and a switch between Standard and Legacy at the same address.
- Check no remembered key, wrong key, a custom key, reset to Access key and client reconnect after a firmware restart. During web BLE reset verify that pump and fan outputs remain unchanged.
- Test a Cyrillic SSID, 32-byte SSID, 63-byte password, open network, bad tag, stale nonce, reordered fragments and a wrong router password. Check the old profile survives failure and the new one survives a normal reboot.
- Retest Standard 1.1, original Mk1 and Mk2. The tests in tests/test_wifi.py exercise a simulated responder. Physical Windows and ESP32 acceptance testing remains necessary.

## Pump status in Standard 1.4.0

This section covers pump control in CWC Standard, including the combined relay and MOSFET mode and adjustable pump PWM limits in 1.6.0. OUWCC can turn the pump on and off in all three modes. The ESP32 web interface sets the mode, PWM limits and target. Standard 1.7.0 adds a BLE command to change the live PWM target. Mode and limits remain web settings.

### Commands and state

Use the existing authenticated CWC session over NUS. Frame examples below use hex. PWM values are integer percentages.

| Operation | NUS write |
|---|---|
| Turn the pump on | FE 1C 01 00 00 00 00 EF |
| Turn the pump off | FE 1C 00 00 00 00 00 EF |
| Read pump telemetry | FE 4B 00 00 00 00 00 EF |
| Set pump PWM target to 80% in Standard 1.7.0+ | FE 4D 01 50 00 00 00 EF |
| Read simulated flow | FE 32 00 00 00 00 00 EF |

Check bit 6 (0x40) of the capabilities reported by command 0x48 before requesting 0x4B. After login, read the current state before sending control commands. Confirm changes with the pump bit in 0x43 or 0x4B. The firmware does not send an echo or a dedicated 0x1C acknowledgment. A successful GATT write only confirms delivery. Re-read state on timeout. A repeated on command is idempotent and does not restart the PWM ramp. FE 7F 1C 03 00 00 00 EF means the requested PWM output is unavailable. The UI should still allow an off command.

### Telemetry and display

The firmware replies to 0x4B and sends unsolicited 0x4B notifications when pump telemetry changes.

~~~text
FE 4B flags min max target applied EF
~~~

| Flag | Meaning |
|---|---|
| bit 0 (0x01) | A PWM mode is selected |
| bit 1 (0x02) | The pump is commanded on |
| bit 2 (0x04) | The PWM output is ready |
| bit 3 (0x08) | Combined relay and MOSFET mode, introduced in Standard 1.6.0 |
| bit 4 (0x10) | Flow is unmeasured, always set on sensorless Standard 1.8.1 |
| bit 5 (0x20) | Compatibility flow simulation enabled, Standard 1.8.1+ |

Decode bit 3 first for **Relay + MOSFET**, then bit 0 for **MOSFET PWM**, otherwise display **Relay**. Both PWM modes set bit 0 for client compatibility. In relay mode, display the switch and on/off status. The applied field is 0 or 100 in that mode. In either PWM mode, display the reported Min–Max range, target and applied duty. The 1.6.0 initial limits are 60–100%. User settings supersede these defaults. Percentages describe PWM duty. The firmware does not report RPM or measured voltage.

Example: FE 4B 0F 3C 64 50 64 EF means combined mode, pump on and PWM ready, a 60–100% range, an 80% target and 100% applied duty. An applied value of 0% is valid while the pump is off or while the relay is settling. In combined mode the ESP32 closes the relay, waits 50 ms, then starts PWM. Both PWM modes start at the configured maximum, then ramp to the target. Standard 1.7.0 lets the user set both durations in the ESP32 web UI from 0 to 10,000 ms. Defaults are 2,000 ms at maximum and a 1,500 ms ramp. Read applied duty from 0x4B throughout these stages. The displayed target should stay constant while applied duty changes during startup.

Do not require a separate relay command from OUWCC. In combined mode 0x1C still controls the entire sequence. In Standard 1.6.0 and earlier, the PWM target is read-only over BLE. In Standard 1.7.0 and later, use 0x4D with en=1 and a requested duty of 0–100 in byte 3. It replies with 0x4B, clamps the target to the configured pump limits and leaves the power state unchanged. This live override is kept in RAM. The ESP32 restores the last web-saved target after a reboot. In relay-only mode or when PWM is unavailable, the response is FE 7F 4D 03 00 00 00 EF.

Enable the manual PWM slider only when command 0x48 reports firmware 1.7.0 or later and 0x4B confirms a ready PWM mode. Keep 0x1C as the independent power control. For automatic operation, store a separate pump PWM curve in the OUWCC temperature profile. Interpolate its PWM points, clamp the result to the pump range and use the existing pump timers and idle thresholds for power. Keep the existing on/off graph in relay mode. During a thermal override, turn the pump on and request the configured maximum.

### Sensorless flow reporting in Standard 1.8.1

The version response is `FE 48 01 01 08 01 FF EF`. Read `0x4B` after login and process its notifications when the checkbox changes. Decode flags by mask. Show pump power from bit 1 separately from **Flow unmeasured** (bit 4). When bit 5 is set, label compatibility values as simulated. On earlier CWC firmware treat flow as simulated even when bits 4 and 5 are clear. Never infer measured circulation from missing flags, commanded power or PWM.

| Simulation | Pump command | Reply to 0x32 | Display |
|---|---|---|---|
| Off | Either | FE 32 00 FF EF | Flow unmeasured |
| On | Off | FE 32 00 00 EF | Pump off, flow unmeasured |
| On | On | FE 32 00 02 EF | Simulated circulation, flow unmeasured |

Query 0x31 uses the same values. Treat 0xFF as unavailable. Exclude all three sensorless values from physical flow protection logic. The checkbox in **Cooling controls → Pump** defaults to on for compatibility and persists across reboots. Changing it leaves the pump command untouched.

### Acceptance checks

- Connect with the pump already running and show its reported state without changing the outputs.
- Toggle the pump in all three modes. Check that the selected mode and target survive reconnecting.
- In combined mode, accept 0% applied during relay settling, then show the configured maximum and ramp. Confirm that switching off clears the applied duty.
- Save a range such as 65–85% in the ESP32 web interface and check that OUWCC receives the new values without reconnecting.
- Test a controller that does not advertise bit 6. Preserve pump on/off through 0x1C and 0x43 in that case.

For the read-only pump PWM status extension in CWC Legacy 1.4.0, see the [Legacy pump setup guide](README-Legacy.md#данные-для-ouwcc). The stock Mk1 connection continues to use its original commands.

## Fan PWM ranges in Standard 1.5.0

Bit 7 (0x80) in the capabilities response 0x48 advertises independent fan limits. After login and capability discovery, send FE 4C 00 00 00 00 00 EF. The reply is FE 4C 01 radiatorMin radiatorMax caseMin caseMax EF. The firmware also notifies 0x4C when either range changes. Firmware 1.5.1 and later accepts min 0–100 and max 1–100, with min at most max. Earlier 1.5.0 used min 1–100. A target of 0% leaves PWM at zero, even when the channel is enabled. No new BLE writes are needed. Save limits with the web settings.

Keep the existing 0x42 query and layout. Its minima now reflect the saved values. For older firmware the client can use the minima from 0x42 and assume maxima of 100. Display the reported min and max on the manual slider. Use absolute duty percentages for sliders, curves and BLE writes. Clamp each enabled target once to the reported limits. For a 20–80% range, 60% sends decimal 60 (0x3C). Equal limits give a fixed duty. Send en=0 for power off. With a zero minimum, en=1 and duty 0 leave the channel enabled at zero PWM.
