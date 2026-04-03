# BLE HID Proxy - ESP32-C3 SuperMini

## Hardware
- ESP32-C3 SuperMini, ESP-IDF v6.1, Debian 13
- Editor: Vim + terminal
- Puerto: /dev/ttyACM0

## Objetivo
Puente BLE → USB-Serial → Python/uinput en PC
Mando: VR Empire Control Reality Virtual (BLE genérico, perfil HID múltiple)
Modos: mouse y gamepad según configuración del mando

## Estado actual
- ESP-IDF instalado en ~/.local/esp/esp-idf
- Proyecto wifi_scan funcionando (consola USB interactiva operativa)
- Consola: ESP_CONSOLE_USB_SERIAL_JTAG habilitado en menuconfig
- CMakeLists requiere declarar dependencias explícitamente (ESP-IDF v6)

## Próximo paso
1. Crear proyecto ble_sniffer en ~/esp/ble_sniffer
2. Conectarse al mando por BLE y volcar reportes HID crudos por serial
3. Identificar estructura de reportes en modo mouse vs gamepad
4. Construir el proxy completo + script Python con uinput

## Notas importantes ESP-IDF v6
- Headers USB: driver/usb_serial_jtag.h y driver/usb_serial_jtag_vfs.h
- Todas las dependencias van en REQUIRES del CMakeLists del componente
- fullclean necesario al cambiar CMakeLists
