# Bird Frame (LG webOS)

Render the live Bird collage and push it to a **rooted LG webOS TV** running
[`webos-frame`](https://github.com/jrocharodrigues/webos-frame), on an interval,
so it displays automatically whenever **Always Ready / Gallery Mode** is active.

## Setup

1. Install **`webos-frame`** (`com.impecabel.frame`) on your rooted LG webOS TV
   and enable **Always Ready / Gallery Mode** in TV Settings.
2. In Home Assistant, open the **Bird Frame (LG webOS)** Configuration tab:
   - `tv_ip` — leave blank to auto-discover your LG TV from Home Assistant's
     `webostv` integration, or set the TV IP explicitly (e.g. `192.168.1.126`).
   - `birdnet_go_url` — leave blank if BirdNET-Go runs as a Home Assistant
     add-on/app on the same host, or set `http://<BIRDNET_IP>:<PORT>`.
   - `resolution` — `1920x1080` (default for `webos-frame`).
3. Start the app, then open **Bird Frame** in the Home Assistant sidebar to see
   the live preview and click **Render & Push Now**.
4. When your TV is in **Always Ready / Gallery Mode** (`com.webos.app.lifeonscreen`),
   `webos-frame` displays the pushed collage automatically and hides it as soon
   as you exit Gallery Mode.

## HTTP Endpoints on the TV (`:8095`)
- `POST http://<TV_IP>:8095/image` — upload PNG/JPEG to display
- `POST http://<TV_IP>:8095/clear` — clear custom image and show LG Gallery+
- `POST http://<TV_IP>:8095/config?dim=0.85` — adjust OLED brightness dimming (`0.05`–`1.0`)
- `GET http://<TV_IP>:8095/status` — check current state

## Credits
Adapted from [adamoberley/HABirdDashboard](https://github.com/adamoberley/HABirdDashboard) (MIT License).
