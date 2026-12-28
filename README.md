# E-paper note

A Wi-Fi-connected e-paper display for personal notes and quotes, powered by an ESP32. Create and schedule messages from a web app, then cycle through them with the push of a button. Made with AI.

## Final product

![E-paper note — photo 1](images/PXL_20261224_201329977.jpg)

![E-paper note — photo 2](images/PXL_20261224_201345705.jpg)

![E-paper note — photo 3](images/PXL_20261224_201356571.jpg)

## Components

- Espressif Systems e-paper display with a built-in ESP32
- Small push button
- Hookup wires
- USB cable for power and flashing

## Run locally

Requires Node.js 22.12+ and npm.

1. Create a Supabase project, run `app/schema.sql` in its SQL editor, and create an email/password user in Supabase Auth.
2. Create `app/.env.local` with your project's URL and publishable key:

   ```env
   VITE_SUPABASE_URL=https://your-project.supabase.co
   VITE_SUPABASE_PUBLISHABLE_KEY=your-publishable-key
   ```

3. Start the development server:

   ```sh
   cd app
   npm install
   npm run dev
   ```

Open the local URL printed in the terminal and sign in with your Supabase user. Restart the server after changing environment variables.

## Flash the hardware

Install ESP-IDF and open a terminal with its environment activated (`idf.py` available). The firmware targets an ESP32-S3 with 8 MB flash; the checked-in configuration was generated with ESP-IDF 6.1.1.

Connect the board over USB, then run from the repository root:

```sh
cd hardware
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

Replace `/dev/cu.usbmodemXXXX` with your board's serial port (for example, `/dev/ttyACM0` on Linux or `COM3` on Windows).

After flashing, follow the Wi-Fi setup details on the display: join its hotspot, open `http://192.168.4.1`, and enter your 2.4 GHz Wi-Fi credentials. The setup hotspot stays open for four minutes, with a fresh four-minute window after Wi-Fi connects to upload your pairing file. Hold the device button for five seconds to reopen setup.

## How it works

The React app saves your messages in Supabase. You can add, edit, pause, and schedule messages, and preview them in the browser. The ESP32 firmware in `hardware/` syncs messages over Wi-Fi and shows them on the e-paper display; messages cycle automatically every hour, and its button advances to the next message immediately. Case models are in `cad_models/`.

