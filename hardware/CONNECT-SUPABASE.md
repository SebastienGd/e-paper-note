# Connect the physical button to your dashboard

Local firmware and dashboard code are ready. The database migration must be
applied to your Supabase project before pairing works. It has not been applied
by this workspace session. GitHub Pages has not been published by this session.

## 1. Apply the database migration

In your existing project's Supabase SQL Editor, run
`supabase/migrations/202612210001_device_messages.sql` once. It preserves the
existing `messages` table and notes, adds owner-scoped devices, and creates
`register_e_paper_note`, `revoke_e_paper_note` and `device_messages` RPCs.

Use your existing dashboard email/password account. For a new project, create
a confirmed user in Authentication and disable public signups if this is a
private gift dashboard. The dashboard still uses Supabase Auth and per-owner
row-level security. No service-role key belongs in the dashboard or firmware.

The device calls the read-only `device_messages` RPC over HTTPS with a public
publishable key plus its own random, revocable credential. The database stores
only the credential's SHA-256 digest, using PostgreSQL's established pgcrypto
implementation. The RPC can read only active, due notes belonging to the
credential's owner. Direct anonymous table access remains revoked. See
[Supabase API keys](https://supabase.com/docs/guides/getting-started/api-keys).

## 2. Run the updated dashboard

The existing dashboard from `../e-paper` was copied into `admin/` so all changes
are within this writable project. Your original dashboard files are unchanged.
The local public Supabase settings were copied into ignored `admin/.env.local`.

With Node 24:

```sh
cd admin
npm ci
npm run dev
```

Sign in, then use **Settings → Create pairing file → Download pairing file**.
The name and scheduling time zone belong to this device. Keep the downloaded
`e-paper-note.pairing.json` private; it grants read access to your notes. It contains
no account password or privileged Supabase key. The token is shown only through
this download; create another device credential if the file is lost.

Messages must use printable ASCII and fit four 232-pixel-wide text lines, at
most 80 characters. The dashboard validates against the actual firmware font
widths. The firmware also validates responses. Up to 64 distinct active, due
messages are cached, choosing the newest entries if there are more. Paused and
future-dated messages are excluded. Dates use the device's selected IANA time
zone; the dashboard's labels use your browser's time zone.

## 3. Flash the firmware

From the project root in your ESP-IDF shell:

```sh
idf.py -p /dev/cu.wchusbserial110 flash monitor
```

Use **flash**, not app-flash: this version also installs the partition table.
The app partition grows to 2 MiB and a dedicated 128 KiB `notes` NVS partition
stores pairing plus cached messages in one versioned snapshot. Existing Wi-Fi
NVS and PHY addresses are preserved. Do not run erase-flash. The panel driver,
renderer, GPIO pins and five-second Wi-Fi setup action are unchanged.

## 4. Pair and press

1. Let e-paper-note connect to your saved home Wi-Fi.
2. Hold MENU or your IO40-to-GND button for five seconds.
3. Join the displayed e-paper-note hotspot and open **http://192.168.4.1**.
4. Under **Connect your dashboard**, upload the pairing file.
5. Wait for **Connected to your dashboard. Messages are saved for offline use.**
6. Short-press the physical button to return to notes and select a random one.

The device first synchronizes its clock for TLS certificate verification, then
validates the credential and saves the pairing with its first message batch.
An invalid pairing never replaces a working saved pairing or cache. Setup must
be connected to home Wi-Fi at the same time; an upload times out after 90 seconds
if Wi-Fi or clock synchronization is unavailable. UDP NTP access to pool.ntp.org
is needed before the first HTTPS request after boot.

Pairing retries temporary connection errors and HTTP 408, 429 and server errors
every five seconds within the 90-second setup attempt. Invalid credentials and
missing endpoints stop immediately. The original pairing and offline cache stay
intact until the replacement is verified and saved. Network time is confirmed
through SNTP rather than a fixed minimum date, and clock acquisition restarts
every 30 seconds while waiting.

If pairing fails, the setup page distinguishes disconnected home Wi-Fi, clock
timeouts, DNS/internet failures, TLS failures, rejected credentials and missing
database endpoints. A clock timeout means no Supabase request has been made yet.
The USB serial log also reports the HTTP status and ESP-IDF error without printing
the pairing credential. Run `idf.py -p /dev/cu.wchusbserial110 monitor` in your
ESP-IDF terminal to capture that error (substitute your device's port).

Each short press selects from memory, excluding the current text whenever at
least two different messages exist. It never waits for a network request. Sync
runs on a separate task every five minutes and after Wi-Fi reconnects. Unchanged
responses do not rewrite flash. A successful empty response clears old notes
and shows `No active messages.` Errors retain the previous cache. On power-up,
the saved cache is loaded without needing internet; built-in notes are used
until the first pairing succeeds.

**Disconnect** in dashboard Settings revokes future reads. Already cached notes
remain on the device, which is necessary for offline use. Pairing again with a
new credential replaces its saved pairing and cache after a successful sync.

## GitHub Pages

The root `.github/workflows/pages.yml` builds the `admin/` directory using Node 24.
For a repository containing this project layout, select **GitHub Actions** under
Settings → Pages and configure these Actions repository variables:

- `VITE_SUPABASE_URL`
- `VITE_SUPABASE_PUBLISHABLE_KEY`

Push to `main` or run **Publish e-paper-note dashboard**. Only `admin/dist/` is
published. Never commit `.env.local`, downloaded pairing files, device tokens or
notes exports. If updating your original dashboard-only repository instead,
copy the contents of `admin/` and adapt the workflow paths to that layout.

## Verification

Completed locally: ESP-IDF firmware build, dashboard production build,
AddressSanitizer/UndefinedBehaviorSanitizer host checks for message parsing,
pairing validation and random selection, existing renderer/Wi-Fi checks, and
JavaScript screen-layout validation.

The SQL regression script is `tests/database.sql`. Run it only in a disposable,
empty PostgreSQL database; it creates test auth roles and users. It covers owner
isolation, read-only device access, future/paused filtering, empty responses and
revocation. Local execution was blocked by this environment's shared-memory
restriction, so the live migration and SQL behavior still require verification.

After deploying, check on hardware:

- Pair, then press repeatedly with at least two messages: no consecutive repeats.
- Edit/pause/schedule notes; wait five minutes and verify eligible content.
- Turn off the router and power-cycle the device: cached notes and buttons work.
- Restore Wi-Fi: updates resume without a reboot.
- Pause every note: the next successful sync clears previous notes.
- Revoke the device: later syncs are rejected; cached messages remain usable.
- Upload a wrong pairing: the original pairing and cache remain intact.
