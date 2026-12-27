# e-paper-note • CrowPanel 2.13-inch

Native ESP-IDF 6.0.2 starter for ESP32-S3. Native Wi-Fi setup and reconnection; no Arduino, PSRAM or external component required. This is a standalone project. Extract separately from any existing project. Flashing replaces the factory application, so back up the original firmware first if you want to keep it.

## First run on a Mac

Use a USB-C data cable. Start in the extracted directory containing CMakeLists.txt in an ESP-IDF shell. Compare the port list with and without the device. Substitute your actual port.

```sh
idf.py set-target esp32s3
idf.py build
ls /dev/cu.*
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

Run set-target only on initial setup. It resets configuration. Exit monitor with Ctrl+]. For uploads that stall at Connecting, hold BOOT, tap RESET and release BOOT when the upload starts. Reset after flashing if needed.

Expect a full refresh and "You feel like home." Messages have no automatic heart. Optional attribution appears in smaller text below the quote. On the first boot, Wi-Fi setup instructions follow. A short MENU or external-button press advances the note on release. Holding either button for five seconds opens Wi-Fi setup without advancing the note. A flash or brief inversion during refresh is normal. Buttons are debounced in a separate task; repeated presses during a refresh coalesce into one pending advance.

## Wi-Fi setup

1. Flash with `idf.py -p /dev/cu.wchusbserial110 flash monitor` (substitute your port).
2. With no saved credentials, the screen shows `e-paper-note-XXXXXX`, a generated password marked `PW:`, and `192.168.4.1`.
3. Join that hotspot on your phone or laptop using the displayed password. Stay connected if your phone warns that it has no internet. Open the captive sign-in page, or visit **http://192.168.4.1** manually (HTTP, not HTTPS).
4. Enter the exact name of your **2.4 GHz** home network and its password. Hidden networks work by entering their name manually. Open networks accept a blank password; secured networks require a WPA2-compatible personal network. Enterprise login and upstream captive portals are not supported.
5. Allow up to 30 seconds. Once an IP address is acquired and credentials are saved, the page confirms success. The setup hotspot stays open for another ten minutes so you can upload `e-paper-note.pairing.json` under **Connect your dashboard** on the same page. Short-press the button to return to notes. Receiving an IP address confirms the local Wi-Fi connection, not internet or Supabase connectivity.

To change networks, hold either button for five seconds. A fresh hotspot password appears each time setup opens. While setup is already open, another long press redisplays its instructions and extends the window. A short press returns to messages and advances normally; setup continues in the background.

Credentials persist in NVS and survive ordinary reflashing and power cycles. Failed replacement credentials do not overwrite the saved network; the device resumes trying the previous one. If the router is unavailable, it retries in the background with a 30-second connection window and a backoff from 2 to 60 seconds. Messages and buttons work throughout. Router loss does not automatically expose a hotspot: use the long press to change networks. Setup expires after ten minutes without a submission, even on first boot; a long press reopens it.

The setup hotspot uses a generated WPA2 password, and the HTTP endpoints accept connections only through its IP address. A per-session token protects credential submissions. The portal never returns or logs the home Wi-Fi password. NVS storage is not encrypted in this development configuration. Initialization/storage errors are logged rather than automatically erasing NVS.

## External button

Flash and test MENU first. Disconnect all power. Connect a normally open dry contact between GPIO40 and GND on the GPIO header. Check labels on your PCB. Do not use VCC or the UART header. On a four-leg tactile switch use two pins that connect only when pressed. This firmware uses internal pull-ups. Disconnect the switch before running other firmware that might drive GPIO40 as an output.

## Settings and recovery

The font uses thicker strokes for readability. Panel color correction is enabled
in this project's configuration to show black text on a white background on your
display. For a different panel that shows reversed colors, toggle **Reverse black
and white (panel polarity correction)** under **e-paper-note** in `idf.py menuconfig`.
This setting changes the final image colors independently of rotation.

Use `idf.py menuconfig` → e-paper-note to choose GPIO41 instead, rotate the text by 180 degrees, or force the controller. Save and run the flash monitor command again. The last command rebuilds changed sources.

Automatic selection estimates the controller from the idle BUSY level after hardware reset. This is a heuristic, not a chip ID read. Original SSD1680 expects idle low. The newer Elecrow arduino-v1.2 sequence uses idle high. If the display stays unchanged, note the selected controller and any BUSY error in the serial monitor. Confirm the panel revision with the vendor and select the corresponding profile. The firmware stops display writes on a timeout or missing refresh pulse. A successful SPI transfer cannot prove the glass is showing the right pixels.

## Editing

Change main/messages.h, then flash again. Use straight quotes, printable ASCII and up to four lines. Text wraps at word boundaries or breaks long words. Use \n for a forced line break. An unsupported note shows "Check messages.h". A local renderer check on a computer with a C compiler is available with

```sh
cc -std=c17 -Imain tests/test_render.c main/render.c -o /tmp/e-paper-note-check
/tmp/e-paper-note-check >/dev/null
```

The physical button now selects random cached messages without an immediate repeat. HTTPS synchronization, persistent offline caching, device pairing and an updated React dashboard are included. Follow [Connect Supabase](CONNECT-SUPABASE.md) to apply the database migration, run the dashboard and pair the device. Live Supabase migration and GitHub Pages publication still require deployment access.

`wifi_setup.c` owns Wi-Fi, NVS credentials and connection retries in its own FreeRTOS task. `setup_portal.c` owns HTTP and DNS; `setup_protocol.c` contains bounded parsers that can be tested on a host. `button.h` implements debounce and short/long press detection. Network/UI events use task notifications, and only the existing display owner touches SPI. `wifi_setup_status()` exposes connection state to the independent `message_sync.c` synchronization task. The working panel driver and renderer are unchanged by the Wi-Fi implementation.

## Validation

Run the renderer check above and the network/button checks:

```sh
cc -std=c17 -Wall -Wextra -Werror -fsanitize=address,undefined -Imain \
  tests/test_wifi.c main/setup_protocol.c main/render.c -o /tmp/e-paper-note-wifi-check
/tmp/e-paper-note-wifi-check
idf.py build
```

The host checks cover form decoding and length limits, missing/stale tokens, malformed DNS packets, DNS A/AAAA handling, button bounce, long-press suppression, timer wrap and setup-screen fit. They do not exercise the physical radio or a phone's captive-portal behavior.

On-device acceptance checks:

- First boot: join the protected hotspot; test automatic captive opening and the manual URL.
- Correct credentials: verify the saved confirmation and that the setup page remains reachable for dashboard pairing. Short-press to return to notes. Power-cycle and confirm reconnection without setup.
- Wrong credentials: verify an error after 30 seconds and successful resubmission. When replacing an existing network, power-cycle after a failed attempt to confirm the original credentials remain.
- Router outage: continue pressing the button, then restore the router and verify reconnection in the serial log without rebooting the device.
- Hold either button: setup opens once, releasing does not advance, and short presses still advance while setup is active.
- Leave setup idle for ten minutes: it closes; a long press reopens it with a new password.

Wi-Fi APIs follow the [ESP-IDF 6.0.2 Wi-Fi reference](https://docs.espressif.com/projects/esp-idf/en/v6.0.2/esp32s3/api-reference/network/esp_wifi.html) and the installed ESP-IDF captive-portal example.

## Hardware references

[Elecrow schematic and examples](https://github.com/Elecrow-RD/CrowPanel-ESP32-2.13-E-paper-HMI-Display-with-122-250/tree/614fe23c5cbc5faf90df32af314d9e9ee7664e73). See Eagle_SCH&PCB/V1.0, example/arduino/Example Code/2.13_Global_refresh and example/arduino-v1.2/main. Display power GPIO7, BUSY 9, reset 10, MOSI 11, SCLK 12, DC 13, CS 14, MENU 2. The driver uses a padded 4000-byte buffer for 250 × 122 visible pixels. The font subset is from DejaVu Serif, see FONT-LICENSE.txt.

ls /dev/cu.\*
