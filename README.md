# HomeSense

English | [Македонски](README.mk.md)

IoT home security system with a smart doorbell and an indoor home monitoring device.

## What the system does

The system consists of two devices that send notifications to my phone over Wi-Fi using the [ntfy](https://ntfy.sh) service.

**Smart doorbell (ESP32-CAM)**
- when someone touches the button, it takes a photo of the visitor and sends it to my phone
- the notification opens a live video stream
- with the Coming, Package and Not home buttons, a voice reply is played through the speaker
- if the mode is Away and nobody answers within 15 seconds, it automatically plays a reply that I am not home
- every minute it reports that it is online and how strong its signal is

**Indoor monitoring device (Arduino Mega and NodeMCU)**
- measures temperature and humidity (DHT11) and sends an urgent notification above 35 °C
- measures gas and smoke (MQ-2), learns the normal level of the room by itself and sends an urgent notification when it rises by 100
- detects motion (PIR) and in Away mode, if I do not enter the PIN within 15 seconds, sends an urgent notification
- I switch between Home and Away mode from my phone or from the keypad with a PIN
- when I switch to Away from the keypad, I have 15 seconds to leave, and when I come back I have 15 seconds to enter the PIN
- a guest PIN that works for one entry and one exit and is deleted automatically if it is not used within 1 hour
- three wrong PINs send an urgent notification, and in Away mode they trigger the alarm immediately
- I can silence the gas or heat alarm for 5 minutes with the PIN and D
- every notification has the Status, Away or Home, and Guest PIN buttons
- when someone rings, a sound plays inside and the LED strip blinks blue

## LED strip colors

| State | Color |
|---|---|
| Home | green |
| Away | red |
| Leaving (15 seconds) | purple, blinking |
| Entering (15 seconds) | yellow, blinking |
| Doorbell ringing | blue, blinking |
| Alarm (motion, heat, gas or wrong PIN) | all colors, blinking |

## Parts

| Device | Parts |
|---|---|
| Indoor | Arduino Mega 2560, NodeMCU V3 (ESP8266), DHT11, HC-SR501, MQ-2, active buzzer, WS2812 LED strip (10 LEDs), 4×4 keypad, resistors 2×1K and 2×220R, 5V 2A adapter |
| Doorbell | ESP32-CAM (AI Thinker) with ESP32-CAM-MB for uploading code, TTP223, DFPlayer Mini, 4Ω 3W speaker, microSD card, 220 µF capacitor, 5V 2A adapter |

## Structure

```
vnatresen_ured_mega/       code for the Arduino Mega
vnatresen_ured_nodemcu/    code for the NodeMCU
zvonce_esp32cam/           code for the ESP32-CAM
testovi/                   tests for the keypad and the LED strip
```

## Setup

1. In each of the three folders I copy `secrets_example.h` to `secrets.h` and enter the Wi-Fi network, the password, the alarm PIN and the ntfy topic name. The topic name must be the same on the NodeMCU and the ESP32-CAM. The `secrets.h` file is not uploaded to GitHub.
2. Arduino IDE libraries: DHT sensor library, Adafruit NeoPixel, Keypad, DFRobotDFPlayerMini.
3. Boards: esp8266 for the NodeMCU (NodeMCU 1.0), esp32 for the camera (AI Thinker ESP32-CAM, Partition Scheme Huge APP).
4. On the microSD card (FAT32), in a folder named `mp3`, I put the voice replies `0001.mp3`, `0002.mp3` and `0003.mp3`.
5. In the ntfy app on my phone I subscribe to the topic from `secrets.h`.

The Wi-Fi network must be 2.4 GHz.
