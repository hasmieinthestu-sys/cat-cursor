![Cat Cursor settings](share/studio.png)

# Cat Cursor for Hyprland (Playground Fork)

Free, community-extended Linux/Hyprland fork of [brocketdesign/cat-cursor](https://github.com/brocketdesign/cat-cursor), built on top of the Hyprland Linux port by Jiri Popek ([`jardous`, PR #10](https://github.com/brocketdesign/cat-cursor/pull/10)).

The presets and sound effects come from upstream revision
`6c4a85cf945ceb73bed632f1c0c596e6c654696a`. The build translates the Windows
rig, poses and shader to C++ and OpenGL. The Hyprland event handling and Qt
editor are Linux-specific. The MIT license in [LICENSE](LICENSE) covers the
Linux code only; upstream code and assets retain their existing terms.

## What's new in this fork

- **Autonomous spring pursuit & clean look** — Smooth critically-damped cat movement that follows behind your pointer with configurable **Distance** (`0–150`) and a **White outline** toggle (off by default).
- **2 interactive 3D balls** — Coral-pink 3D yarn ball and lime-green 3D tennis ball with vertical gravity bounce, rolling spin, elastic ball-to-ball collisions, drag-to-throw, and cursor bumping.
- **Free roam & long stealth stalking** — Cats mix playful bursts with calm free-roam strolls, then lock onto a far ball for a dramatic `5–9.5s` tiger stalk (stealth creeps, frozen pauses, coiled butt-wiggle) before rushing in to tackle or bat it.
- **6 random stealth stalking props** — Every ball stalk pops in a non-repeating prop that vanishes in a puff when the cat gets the ball:
  - Potted bush tree (rustles as the cat hides behind and peeks out)
  - Warm wooden cupboard (ajar door & teacup)
  - Mid-century mahogany retro CRT TV (rabbit ears & scanlines)
  - Creeping cardboard box (lifts during stealth steps, stays behind on pounce)
  - Tactical red-dot laser & rotating crosshair locked onto the ball
  - Potted flowering cactus
- **Koi fish puddle** — During free roam, an organic translucent puddle with lily pads, a lotus bud, and 3 animated Koi fish can appear; both cats stroll to its rim, watch the fish, and dab their paws to splash and scatter them (brushing your cursor fast across the puddle ripples/scatters them too).
- **2nd glasses-wearing Studio PC cat** — A cozy boutique desktop workstation (no dark translucent backdrop!) featuring a walnut-slat SFF PC tower with warm-amber fans, satin-cream monitor on a brushed-aluminum stand, artisan mechanical keyboard, wireless cream mouse, and steaming terracotta mug. Cat #2 types along, spectates Cat #1, joins play on right-click, and supports **left-drag to move** plus **`Alt + scroll`** (or **Desk size / Desk X / Desk Y** sliders) to resize.
- **Directional petting & belly-play** — Gently stroke the cat's head to lean and purr with happy eyes and hearts; gently rub its torso to trigger side-lying bunny-kick belly-play with a soft hug-lock over Hyprland IPC and instant escapes on fast flick, sustained pull, click, scroll, or keypress.
- **Ephemeral keyboard reactions** — Optional read-only non-blocking `/dev/input/by-id/*-event-kbd` listener triggers a curious `?` head-tilt, startled `!` hop, and typing animation (never logs, buffers, stores, or transmits keystrokes).

## Controls

| Action | Control |
|---|---|
| Switch Cat #1 (`Follow mouse` ↔ `Free roam`) | **Right-click** Cat #1 |
| Switch Cat #2 (`Back to work!` ↔ `Let's play!`) | **Right-click** Cat #2 |
| Move Studio PC & seated Cat #2 | **Left-drag** the PC or seated Cat #2 |
| Resize Studio PC & Cat #2 | **`Alt + scroll wheel`** over the PC/Cat #2 (or **Desk size** slider) |
| Throw either 3D ball | **Drag & release** the yarn ball or tennis ball |
| Pet head / start belly-play | Gently stroke the cat's head or rub its torso (flick away to release) |
| Call out | Double-click or change output volume |
| Hearts or tumble | Shake gently or quickly |
| Start, pause, or resume globally | Bind `catcursor --toggle` in Hyprland |
| Pause / shortcuts / quit in settings | `Space` / `?` / `Q` |

Open **Cat Cursor** in your launcher to customize colors, size, follow distance, desk cat size/position, free roam, yarn balls, and white outline. Hide or close the window to keep the overlay running; use **Quit** to exit. Volume starts at zero. Settings are saved in `~/.config/CatCursor/Hyprland.conf`.

`catcursor --background` starts without opening the editor. `catcursor --toggle` starts it in the background or toggles an existing instance.

## Install on Arch / CachyOS (Hyprland)

### 1. Dependencies

```bash
sudo pacman -S --needed cmake ninja python glm libepoxy qt6-base qt6-declarative qt6-multimedia qt6-svg qt6-wayland layer-shell-qt gtest
```

Make sure your user can read `/dev/input/by-id/*-event-mouse` (and optionally `*-event-kbd` for typing/`?`/`!` reactions):

```bash
sudo usermod -aG input "$USER"
# Log out and back in if you weren't already in the input group
```

### 2. Build, test, and install

Run from `linux/` in a full checkout (the build reads animation sources from `../windows/` and sound effects from `../Sounds/`):

```bash
cd linux
dbus-run-session -- ./bin/test -V
cmake --install build --prefix "$HOME/.local"
```

### 3. Run

```bash
~/.local/bin/catcursor --background
```

## Notes & Safety

- Targets one monitor at `(0, 0)`, a Hyprland Lua session (`0.57+`), systemd user services, `pactl`, and readable `/dev/input/by-id/*-event-mouse` devices. It observes mouse/keyboard events without grabbing them.
- The overlay passes input through to underlying windows, including while dragging balls or repositioning the Studio PC.
- Cursor replacement temporarily hides the system cursor (an independent helper restores visibility on exit or missed heartbeat). Emergency restore:
  ```bash
  hyprctl eval 'hl.config({cursor={invisible=false}})'
  ```
- Keyboard listening is strictly ephemeral (timestamps and beat toggle only — no keylogging, buffering, storage, or network access).
- `python import_styles.py` refreshes preset data from `../Sources/Style.swift`. The converter in `port.py` depends on the upstream source layout.
