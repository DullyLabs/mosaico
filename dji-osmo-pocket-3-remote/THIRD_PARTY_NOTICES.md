# Where this comes from

The camera protocol, Bluetooth, Wi-Fi, video and motion code (`main/oft_*`, `components/`) is from [OpenFrameTap-Mosaico](https://github.com/qqice/OpenFrameTap-Mosaico), cut down for this remote. MIT, see `LICENSE`.
Its authors also consulted [OpenPocketCine](https://github.com/erik-sutton95/OpenPocketCine), [lib-osmo-ble](https://github.com/yigitkonur/lib-osmo-ble), [djictl](https://github.com/xaionaro-go/djictl) and [reverse-engineering-dji](https://github.com/xaionaro/reverse-engineering-dji).

| Fetched at build time | License |
|---|---|
| [Cisco OpenH264](https://github.com/cisco/openh264) v2.6.0, with `components/oft_openh264/psram.patch` | BSD-2-Clause |
| ESP-IDF and Espressif's CO5300, CST9220, BQ27220 and BMI270 drivers | Apache-2.0; the BMI270's own code is Bosch's, BSD-3-Clause |
| LVGL | MIT |
