\# EV Logger



A diagnostic data logger developed for PUT Motorsport.



\## Hardware



\- STM32 NUCLEO-C092RC

\- ESP32-S3-DevKitC-1



\## Features



\- UART communication between STM32 and ESP32

\- Error logging and storage

\- Web interface for diagnostics

\- Connection status monitoring

\- ADC voltage measurement (in development)



\## Firmware



\- `firmware/STM32` – STM32CubeMX, HAL, C++

\- `firmware/ESP32` – ESP-IDF, C++



\## Configuration



Create `secrets.h` in `firmware/ESP32/main/` and configure Wi-Fi credentials.



\## Code Formatting



To enable automatic code formatting, install `clang-format` and `dos2unix`, then run:



```bash

./tools/install-hooks.sh

```

