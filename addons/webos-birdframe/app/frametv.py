"""Push a rendered JPEG to a rooted LG webOS TV running webos-frame (:8095)."""
from __future__ import annotations

import logging
import requests

log = logging.getLogger("birdframe.frametv")

WEBOS_FRAME_PORT = 8095


class FrameTV:
    def __init__(self, host: str, matte: str = "none") -> None:
        self.host = host
        self.matte = matte
        self.base_url = f"http://{host}:{WEBOS_FRAME_PORT}"

    def push(self, jpeg: bytes) -> None:
        r = requests.post(
            f"{self.base_url}/image",
            data=jpeg,
            headers={"Content-Type": "image/jpeg"},
            timeout=10,
        )
        r.raise_for_status()
        log.info("pushed %d bytes to %s (%s)", len(jpeg), self.host, r.text.strip())
