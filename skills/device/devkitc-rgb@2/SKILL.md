# DevKitC-1 addressable RGB LED

The onboard LED has one data input on GPIO38. Use the native RMT transmit driver and the timing and GRB wire order in the SDK button/RGB example. A useful visual check is a dim red, green and blue sequence. A cached RGB readback confirms the module's last completed write. Use the physical LED to confirm the colour. Wait for outstanding transfers before releasing the RMT channel on stop. [DevKitC-1 v1.1 guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide_v1.1.html)
