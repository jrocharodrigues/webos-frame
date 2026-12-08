# Bird Frame (LG webOS)

Push the live [Bird collage](https://github.com/adamoberley/HABirdDashboard) to
a rooted LG webOS TV running [`webos-frame`](https://github.com/jrocharodrigues/webos-frame)
on an interval — displaying your dashboard whenever Always Ready / Gallery Mode
is active.

- Renders your real collage headlessly (no HA login; reads BirdNET-Go directly)
- Pushes the rendered image in place to `http://<TV_IP>:8095/image` (no duplicate storage)
- Downloads only your station's bird art, cached locally
- Adjustable interval, time window, theme, clock/weather, active hours
- Optional species-name strip along the bottom (`show_names`), sized for the
  panel — a legend for the birds you don't recognise

See **[DOCS.md](DOCS.md)** for setup and options.

> Requires a rooted LG webOS TV running `webos-frame`, an `amd64`/`aarch64`
> Home Assistant host (for Chromium), and a running BirdNET-Go.
