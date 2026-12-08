# webos-frame

Always Ready / Gallery Mode image & BirdNET-Go dashboard frame for rooted LG webOS TVs (`com.impecabel.frame`), plus a **Home Assistant OS Add-on** (`Bird Frame (LG webOS)`).

## 1. TV Receiver (`webos-frame` on port `8095`)
- Watches `com.webos.surfacemanager/getForegroundWindowInfo` for `com.webos.app.lifeonscreen` (LG Always Ready / Gallery Mode) and unmaps immediately when you exit Gallery mode or open Home/Quick Settings.
- Receives PNG/JPEG images via `POST http://<TV_IP>:8095/image` (`GET /status`, `POST /clear`, `POST /config?dim=0.85`), persists the latest image, and shifts ±2 px every 60 s for OLED protection.

## 2. Home Assistant OS Add-on (`Bird Frame (LG webOS)`)
1. In Home Assistant, go to **Settings → Add-ons → Add-on Store → ⋮ → Repositories**.
2. Add:
   ```
   https://github.com/jrocharodrigues/webos-frame
   ```
3. Install **Bird Frame (LG webOS)**, configure your appearance/window options (BirdNET-Go and LG `webostv` IP are auto-discovered if configured in HA, or set `tv_ip` / `birdnet_go_url` manually), and start the add-on.

## Credits
The Home Assistant Add-on (`addons/webos-birdframe`) is adapted from [adamoberley/HABirdDashboard](https://github.com/adamoberley/HABirdDashboard) (MIT License), replacing `samsungtvws` Art Mode uploads with direct HTTP pushes to `webos-frame`.
