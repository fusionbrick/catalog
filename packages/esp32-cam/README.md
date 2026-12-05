# Camera (ESP32-CAM)

Live video from an ESP32-CAM (AI-Thinker pinout, OV2640 or OV3660) on your
Wi-Fi. The Pi relays the stream, so the Studio and the app see it from
anywhere; on the same network the app can open it directly.

1. Fit the camera ribbon (open the black latch, slide it in, close it).
2. Put the board on the **ESP32-CAM-MB** base and plug the base into the Pi.
3. In the Studio, pick this package and fill **Wi-Fi network** and
   **password** (2.4 GHz). Deploy.

| What | Where |
|---|---|
| Video (MJPEG) | `http://<ip>:81/stream` |
| One frame | `http://<ip>/capture` |
| Flash LED | control `flash` (on/off) |

The board announces `cam_url` and `cam_status` over FbSerial, so the Pi finds
the video without scanning the network.

`cam_status` tells what is wrong when there is no video:

| `cam_status` | Fix |
|---|---|
| `no Wi-Fi configured` | Fill `WIFI_SSID` / `WIFI_PASS` and deploy again |
| `Wi-Fi network not found (2.4 GHz?)` | Check the network name; the ESP32 only sees 2.4 GHz |
| `Wi-Fi password rejected` | Check the password |
| `camera not found: check the ribbon` | Reseat the camera ribbon cable |
| `streaming` | Video is live at `cam_url` |
