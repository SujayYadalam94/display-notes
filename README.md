# display-notes
=======
# Love Notes

Draw or type a note on your phone. A few minutes later it appears on a Seeed Studio XIAO 7.5" ePaper Panel in someone else's home.

Everything is free. There is no server: the phone saves the picture to a GitHub repo, and the panel wakes up every 20 minutes to check that repo.

```
[Drawing page on your phone] --saves 3 small files--> [private GitHub repo]
                                                              |
[ePaper panel] --every 20 min: "has the id changed?"----------+
```

## What is in this repo

```
firmware/love_notes/   the program that runs on the panel
  love_notes.ino         main sketch (settings are at the top)
  driver.h               tells the display library which screen this is
  image_format.h         the exact layout of the picture file
  secrets.example.h      template for your Wi-Fi and GitHub details
web/index.html         the drawing page (hosted free on GitHub Pages)
tools/                 tests you can run before flashing
```

The notes themselves live in a **second, private repo** (`display-notes-data`), in a folder called `display/`:

| File | What it is |
|---|---|
| `message.bin` | The picture the panel shows: 800×480, 48,000 bytes |
| `message.png` | The same picture, viewable by people |
| `meta.json` | A small file with an `id`. The panel only redraws when the id changes |

Two repos are needed because free GitHub Pages only works on public repos. This repo holds no secrets and no messages, so it can be public. If you would rather have a single public repo, see [Using one public repo](#using-one-public-repo).

---

## Setup

### 1. Create the two GitHub repos

1. **Code repo (public).** On github.com press **+ → New repository**. Name it `display-notes`, choose **Public**, and create it. Push this folder to it:
   ```sh
   cd display-notes
   git add .
   git commit -m "Love notes"
   git remote add origin git@github.com:YOUR-USERNAME/display-notes.git
   git push -u origin main
   ```
2. **Turn on Pages.** In the `display-notes` repo: **Settings → Pages → Build and deployment → Source: Deploy from a branch**, branch **main**, folder **/ (root)**, **Save**. After a minute the drawing page is at
   `https://YOUR-USERNAME.github.io/display-notes/web/`
   (if your account uses a custom domain, it is `https://your-domain/display-notes/web/`).
3. **Data repo (private).** Create another repository named `display-notes-data`. Choose **Private** and tick **Add a README file** so the `main` branch exists.

### 2. Create two access tokens

The phone needs permission to write notes; the panel only needs to read them. Make one token for each, so the token inside the panel can never change anything.

For each token: **github.com → your picture → Settings → Developer settings → Personal access tokens → Fine-grained tokens → Generate new token.**

| | Phone token | Panel token |
|---|---|---|
| Name | `display-notes phone` | `display-notes panel` |
| Repository access | Only select repositories → `display-notes-data` | Only select repositories → `display-notes-data` |
| Permissions → **Add permissions** → tick **Contents**, then set its Access | **Read and write** | **Read-only** |
| Expiration | Your choice | **No expiration** (see below) |

The Permissions box starts with only **Metadata** in it. That is added automatically and is not enough on its own: press **+ Add permissions**, tick **Contents**, and a Contents row appears with its own Access drop-down.

Copy each token when it is shown; GitHub shows it only once.

**Why no expiration for the panel token:** when it expires the panel stops updating, and the only fix is to reflash the panel over USB. A read-only token for one repo of pictures is a small risk. The phone token is easy to replace (paste a new one into Settings), so give that one any expiry you like.

### 3. Install the Arduino tools

1. Install the [Arduino IDE](https://www.arduino.cc/en/software) (version 2).
2. **Add ESP32 boards.** **Arduino IDE → Settings → Additional boards manager URLs**, paste
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`
   then open **Boards Manager** (left sidebar), search `esp32`, and install **esp32 by Espressif Systems**.
3. **Add the display library.** Go to <https://github.com/Seeed-Studio/Seeed_GFX>, press **Code → Download ZIP**, then in the IDE choose **Sketch → Include Library → Add .ZIP Library…** and pick the file.
4. **Remove TFT_eSPI if you have it.** Seeed_GFX is a modified copy of TFT_eSPI and the two cannot be installed together. Delete the `TFT_eSPI` folder from `Documents/Arduino/libraries/`.

### 4. Fill in `secrets.h`

In `firmware/love_notes/`, copy `secrets.example.h` to a new file named `secrets.h` and fill it in:

- `WIFI_SSID`, `WIFI_PASSWORD`: the Wi-Fi **where the panel will live** (her home). It must be a 2.4 GHz network; the panel cannot join 5 GHz-only networks.
- `GITHUB_OWNER`: your GitHub username. `GITHUB_REPO`: `display-notes-data`.
- `GITHUB_TOKEN`: the **panel** (read-only) token.

`secrets.h` is listed in `.gitignore`, so git will not upload it.

**Testing at home first.** Put your own Wi-Fi in `secrets.h`, test, then change it to hers and flash again before you hand the panel over. To test the final version without being at her place, set your phone's hotspot to the same name and password as her Wi-Fi.

**Changing the Wi-Fi later.** Edit `secrets.h` and flash again over USB (step 5). If she gets a new router, the no-reflash fix is to give the new network the same name and password as the old one.

### 5. Flash the panel

1. Slide the panel's power switch (bottom-left corner) to **ON** and connect it to your computer with a USB-C cable.
2. In the Arduino IDE open `firmware/love_notes/love_notes.ino`.
3. **Tools → Board → esp32 → XIAO_ESP32C3.**
4. **Tools → Partition Scheme → No OTA (2MB APP/2MB SPIFFS).** The program is slightly too big for the default layout; without this step the IDE stops with "Sketch too big".
5. **Tools → Port →** the port that appears when the panel is plugged in.
6. Press **Upload** (the arrow button).

**The panel must be awake to accept an upload**, and it is asleep almost all the time. So:

1. Press **Verify** (the tick button) first and wait for it to finish, so the program is already built.
2. Tap **Reset** (one of the two small buttons behind the stand). When the panel is plugged into a computer, it then stays awake for about a minute.
3. Press **Upload** straight away.

**Do not hold the Boot button.** Seeed's guide suggests Boot + Reset, but on this panel that leaves the chip stuck, and the upload fails with `Wrong boot mode detected (0x1)`. If you see that, tap Reset on its own and upload again.

The first time it starts, the panel shows a welcome screen, then checks for a note. You can change the welcome words at the top of `love_notes.ino` (`WELCOME_LINE_1`, `WELCOME_LINE_2`) and the drawing in `drawWelcomeScreen()`.

### 6. Test end to end

1. On your phone open the drawing page (`…/display-notes/web/`). Add it to your home screen for easy access.
2. Tap **Settings** and enter your username, `display-notes-data`, `main`, and the **phone** token. Save.
3. Draw something and press **Send to the panel**. You should see "Sent! It'll appear within ~20 minutes."
4. Tap the panel's **Reset** button to make it check immediately. The screen flashes for a few seconds and shows your note.
5. To watch what the panel is doing, open **Tools → Serial Monitor** (115200 baud) and tap Reset. It prints each step.

After that the panel checks by itself every 20 minutes. If nothing changed, the screen is not touched.

---

## Using the drawing page

- **Pen / Eraser**, in three thicknesses. **Undo** steps back up to 20 times. **Clear** wipes the page.
- **Text**: type, pick a font and size, drag the words where you want them, then **Place**.
- **Photo**: pick a picture; it is turned into black-and-white dots. Adjust **Size** and **Threshold**, drag it, then **Place**.
- **How it'll look on the panel** shows the exact black-and-white picture that will be sent.
- **History** lists your last 20 notes; tap one to see it or load it back into the canvas.
- **Settings → Forget token** removes the token from that browser.
- If sending fails, the three **download** links give you the files to upload by hand into the `display` folder on github.com (upload `meta.json` last).

The token is stored only in your browser's local storage, never in a repo. Anyone who can unlock your phone's browser could use it, and it only reaches the notes repo.

## Settings in the firmware

At the top of `love_notes.ino`:

| Setting | Default | Meaning |
|---|---|---|
| `CHECK_INTERVAL_MIN` | 20 | Minutes between checks. Shorter means faster delivery and shorter battery life. If you change it, also change `PANEL_CHECK_MINUTES` in `web/index.html` so the "Sent!" message stays true |
| `REPO_IS_PRIVATE` | 1 | 1 for a private notes repo (needs the panel token), 0 for a public one |
| `INVERT_IMAGE` | 0 | Set to 1 if black and white are swapped |
| `MAX_FAILURES_BEFORE_NOTE` | 12 | Failed checks in a row before an "offline" label appears (12 × 20 min = 4 hours) |
| `SHOW_TEST_PATTERN` | 0 | 1 draws a test picture instead of running normally |
| `ALLOW_INSECURE_TLS` | 0 | Leave at 0. See the comment in the sketch |
| `UPLOAD_WINDOW_SEC` | 45 | After Reset, how long the panel stays awake for uploading. Only applies while plugged into a computer |

## What the panel does when things go wrong

- **No Wi-Fi, GitHub unreachable, or a damaged download:** the current note stays on screen and the panel tries again at the next check.
- **After 12 failures in a row (4 hours):** a small label appears in the bottom-right corner, for example `offline: no Wi-Fi` or `offline: GitHub error 401`. The note stays. The label disappears by itself when the connection comes back.
- **Reset button:** check right now.

## Battery

The panel cannot measure its own battery: on Seeed's circuit board the battery is not connected to any pin the processor can read, so there is no low-battery icon.

Seeed quotes about three months for a screen refresh every six hours. Checking Wi-Fi every 20 minutes uses more than that, so expect less. Measured on the panel: a check that finds nothing new keeps it awake for about 5 to 6 seconds, and one that redraws the screen about 11 seconds. Battery life itself has not been measured. To stretch it, raise `CHECK_INTERVAL_MIN`. Leaving the panel plugged into a USB-C charger avoids the question entirely.

## Troubleshooting

**The screen stays blank after flashing.**
Open the Serial Monitor (115200 baud) and tap Reset. If you see nothing at all, check the power switch is ON and the upload reported success. If you see text but the screen never changes, check `driver.h` (below).

**"Sketch too big" when compiling.**
Set **Tools → Partition Scheme → No OTA (2MB APP/2MB SPIFFS)** and upload again.

**Compile error mentioning `EPaper` or `EPAPER_ENABLE`, or the picture is garbage.**
`driver.h` must be in the same folder as `love_notes.ino` and contain `#define BOARD_SCREEN_COMBO 502` and `#define USE_XIAO_EPAPER_DRIVER_BOARD`. A different number selects a different screen. Also make sure the `TFT_eSPI` library is not installed alongside Seeed_GFX.

**Black and white are swapped, or the picture is mirrored.**
Set `SHOW_TEST_PATTERN` to 1 and flash. You should see a white screen with a thin black frame, a solid black block in the top-left corner, stripes across the middle and fine lines below. If the colours are swapped, set `INVERT_IMAGE` to 1. Set `SHOW_TEST_PATTERN` back to 0 afterwards.

**The panel is not updating.**
1. Tap Reset with the Serial Monitor open and read what it says.
2. `Wi-Fi: timed out`: wrong name or password in `secrets.h`, a 5 GHz-only network, or the panel is too far from the router.
3. `meta.json: download failed (401…)`: the panel token is wrong or expired. `(404…)`: wrong `GITHUB_OWNER`/`GITHUB_REPO`/`GITHUB_BRANCH`, the token was not created for that repo, or no note has been sent yet.
4. `No new note`: the panel already shows the latest one. Send a new note and reset again.
5. On a public repo (`REPO_IS_PRIVATE 0`), GitHub can serve a copy up to about five minutes old.

**The drawing page says the token was rejected.**
The phone token expired or was mistyped. Make a new one (step 2) and paste it into Settings.

**I want the welcome screen again.**
In the Arduino IDE set **Tools → Erase All Flash Before Sketch Upload → Enabled**, upload, then set it back to Disabled.

## Checking the image format before flashing

```sh
sh tools/test_format.sh   # the page's encoder vs the firmware's decoder
sh tools/test_send.sh     # the page's Send logic against a pretend GitHub
```

The first runs the real encoder from `web/index.html` on a test picture, decodes the result with the firmware's real `image_format.h`, and compares every pixel and the checksum. On a Mac it needs only the Xcode Command Line Tools. You can also open the drawing page with `?selftest` added to the address to run the encoder checks in your phone's browser.

## Using one public repo

Simpler, but anyone who finds the repo can see every note and all past ones.

1. Skip the data repo and the panel token. Create the phone token for `display-notes` instead.
2. In `love_notes.ino` set `REPO_IS_PRIVATE` to 0. In `secrets.h` set `GITHUB_REPO` to `display-notes` and `GITHUB_TOKEN` to `""`.
3. In the drawing page's Settings, use `display-notes` as the repo name.

## Privacy notes

- With the private setup, notes are visible only to your GitHub account and to the two tokens.
- The panel token sits inside the panel's memory. Someone with the panel, a USB cable and some skill could extract it, which would let them read the notes repo and nothing else.
- Every note stays in the data repo's history. To wipe the history, delete and recreate that repo.
