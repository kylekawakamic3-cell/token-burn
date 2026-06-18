# Claude Token Tracker — Lumberjack Desk Display

A USB desk gadget: a tiny lumberjack on a monochrome OLED fells a forest as you
burn through your Claude.ai usage, and the forest regrows when your usage window
resets.

```
 claude.ai (browser)            your computer                 ESP32 (USB)
 ┌──────────────────┐  HTTP    ┌──────────────────┐  serial  ┌─────────────┐
 │ userscript       │ ───────► │ usage_bridge.py  │ ───────► │ OLED display │
 │ auto-detects     │  POST    │ relays to serial │ U,%,secs │ lumberjack   │
 │ usage % + reset  │          └──────────────────┘          └─────────────┘
 └──────────────────┘
```

Everything runs locally on your machine. No cloud, no accounts, no WiFi.

---

## What it tracks

The display is driven by two numbers pulled from claude.ai:

- **percent used** of your current usage window (the "burn")
- **seconds until reset** (drives the countdown and the forest regrow)

`trees felled = round(percent / 100 × total_trees)`. When the reset time passes,
usage drops and the forest grows back.

> Note: claude.ai's usage data comes from an **undocumented internal endpoint**
> and is an estimate that can change without notice. This is an unofficial hobby
> tool. Use a low polling rate and don't share your session.

---

## Hardware

- ESP32 dev board (any common one with USB)
- SSD1306 **128×64** I²C OLED ("black and white" 0.96"/1.3")
- 4 jumper wires

### Wiring (I²C)

| OLED pin | ESP32 pin |
|----------|-----------|
| VCC      | 3V3 (use 5V/VIN only if your module requires it) |
| GND      | GND       |
| SDA      | GPIO21    |
| SCL      | GPIO22    |

If your OLED uses address `0x3D` instead of `0x3C`, change `OLED_ADDR` in the sketch.

---

## 1. Flash the ESP32

1. Install the **Arduino IDE** and ESP32 board support.
2. In Library Manager, install **Adafruit GFX Library** and **Adafruit SSD1306**.
3. Open `esp32_lumberjack/esp32_lumberjack.ino`, select your ESP32 board + port, Upload.
4. **Test it standalone:** open Serial Monitor at **115200 baud**, line ending = Newline, and type:
   ```
   U,30,3600
   U,80,1200
   U,5,18000
   ```
   You should see trees fall, the countdown change, and (on the last line) the forest regrow.

---

## 2. Run the bridge

Requires Python 3 and pyserial.

```bash
pip install pyserial
cd bridge

# find your ESP32's serial port:
python usage_bridge.py --list

# then run it (close the Arduino Serial Monitor first — only one program can hold the port):
python usage_bridge.py --port /dev/ttyUSB0      # Linux
python usage_bridge.py --port COM5              # Windows
python usage_bridge.py --port /dev/tty.usbserial-XXXX   # macOS
```

Leave this running while you use Claude. To test the whole chain without hardware,
add `--no-serial` and watch the console.

---

## 3. Install the userscript

1. Install **Tampermonkey** (Chrome/Edge/Firefox) or Violentmonkey.
2. Create a new script and paste in `userscript/claude_usage_tracker.user.js`, or
   open the file via the extension's "Utilities → import".
3. Visit **claude.ai → Settings → Usage** once. That makes the page fetch your
   usage, which the script captures and forwards to the bridge.

You should see `[bridge] usage NN% ...` in the bridge console and the display update.

---

## Tuning the auto-detector

The script walks every JSON response from claude.ai looking for a usage-shaped
object (a percent/fraction + a reset timestamp, or a used/limit pair). It worked
against every realistic payload shape tested, but if claude.ai changes their field
names and detection misses:

1. Keep `DEBUG = true` in the userscript.
2. Open the browser console on claude.ai and look for `[usage-tracker] Detected usage ...`
   and the `raw:` object printed next to it.
3. If nothing is detected, search the Network tab (filter: usage / limits) for the
   request that carries your usage, and add its key names to `PERCENT_KEYS`,
   `RESET_KEYS`, `USED_KEYS`, or `LIMIT_KEYS` near the top of the script.

---

## Files

| File | What it is |
|------|-----------|
| `esp32_lumberjack/esp32_lumberjack.ino` | ESP32 firmware: forest + lumberjack animation, serial-driven |
| `bridge/usage_bridge.py` | Local HTTP→serial bridge |
| `userscript/claude_usage_tracker.user.js` | Tampermonkey script that captures usage on claude.ai |

---

## Customizing the display

In the `.ino`:

- `TOTAL_TREES` — size of the forest (and granularity of the gauge).
- `drawTree` / `drawStump` / `drawLumberjack` — the pixel art.
- The header shows `BURN NN%` and the reset countdown; edit `drawHeader` to taste.
- Animation speed: the `80` ms frame interval in `loop()` and the chop timing in `updateModel()`.
