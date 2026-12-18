# Automatic Rotary Bottle Filler

STM32 prototype that indexes bottles under a nozzle, checks bottle presence and runs a timed fill before moving to the next position.

**Full build guide:** wiring, parts list, firmware notes and bench photos are in the [complete Automatic Rotary Bottle Filler guide on SMB Robotics](https://smbrobotic.com/robotics-build-guides/automatic-rotary-bottle-filler/).

![Rotary bottle-filler prototype with pump, display, and controller](assets/project.webp)

**Stage** · Hardware prototype

## System overview

```mermaid
flowchart TD
    A["Rotary carrier and IR presence sensor"] --> B["STM32 fill sequencing"]
    B["STM32 fill sequencing"] --> C["Stepper indexes carrier"]
    B["STM32 fill sequencing"] --> D["Pump runs timed fill"]
    B["STM32 fill sequencing"] --> E["I2C LCD shows status"]
```

## Project notes

- The rotary carrier is moved by a stepper motor. An IR sensor detects a bottle at the filling position.
- An I2C LCD reports system status. The project includes CAD for the pulley drive.

## Components

| Component | Use | Verified model or detail |
| --- | --- | --- |
| STM32F103C8 Blue Pill | Runs the indexing and fill sequence | PlatformIO bluepill_f103c8 target |
| L298N driver | Accepts the four stepper control signals | Firmware uses an eight-state half-step sequence |
| Stepper motor and carrier | Index the bottles under the nozzle | Rotary carrier with separate motor and carousel pulley designs |
| IR bottle sensor | Checks for a bottle at the fill station | Digital input |
| Pump and relay interface | Provide timed water delivery | Discrete relay command from the controller |
| I2C character LCD | Displays sequence status | LCD1602 |

## Pin assignments

| Board | Signal | Pin | Notes |
| --- | --- | --- | --- |
| STM32F103C8 Blue Pill | Stepper driver IN1 | PA6 | Motor-driver logic input from the Blue Pill. |
| STM32F103C8 Blue Pill | Stepper driver IN2 | PA5 | Motor-driver logic input from the Blue Pill. |
| STM32F103C8 Blue Pill | Stepper driver IN3 | PA4 | Motor-driver logic input from the Blue Pill. |
| STM32F103C8 Blue Pill | Stepper driver IN4 | PA3 | Motor-driver logic input from the Blue Pill. |
| STM32F103C8 Blue Pill | Bottle-presence input | PB13 | IR sensor input. |
| STM32F103C8 Blue Pill | Pump relay command | PB12 | GPIOB plus GPIO_PIN_12 in the HAL calls. |
| STM32F103C8 Blue Pill | I2C LCD SDA | PB7 | Explicit Wire pin selection. |
| STM32F103C8 Blue Pill | I2C LCD SCL | PB6 | Explicit Wire pin selection. |
| STM32F103C8 Blue Pill | Green / yellow / red indicators | PA2 / PA1 / PA7 | External status outputs in order. |
| STM32F103C8 Blue Pill | Buzzer | PA8 | Status output. |
| STM32F103C8 Blue Pill | Onboard LED | PC13 | Controller-board status output. |

## Setup and verification

1. Build the firmware with the PlatformIO bluepill_f103c8 environment.
2. Start with a dry bench test. Use the bottle-presence input and LCD to monitor indexing and fill states.
3. Check that the stepper index advances after the fill state and inspect the rotary carrier alignment separately.

## Configuration notes

- Pin source: Firmware_STM32/src/main.cpp, SHA-256 prefix 372698e2ef74.

## Source files

- [source/design/Bari_Pulley_60T_Carousel.step](source/design/Bari_Pulley_60T_Carousel.step)
- [source/design/Choti_Pulley_20T_Motor.step](source/design/Choti_Pulley_20T_Motor.step)
- [source/firmware/platformio.ini](source/firmware/platformio.ini)
- [source/firmware/src/main.cpp](source/firmware/src/main.cpp)
- [source/platformio.ini](source/platformio.ini)
- [source/src/main.cpp](source/src/main.cpp)

## Release notes

- The original controller firmware is paired with its PlatformIO board configuration and the two pulley STEP designs.

## Project images

![Prototype with the rotary bottle carrier, nozzle and STM32 control board.](assets/images/assembled-bottle-filler.webp)
*Prototype with the rotary bottle carrier, nozzle and STM32 control board.*

![CAD render of the 20-tooth motor pulley.](assets/images/motor-pulley-render.webp)
*CAD render of the 20-tooth motor pulley.*

![CAD render of the 60-tooth carousel pulley.](assets/images/carousel-pulley-render.webp)
*CAD render of the 60-tooth carousel pulley.*

![Project CAD render of the 20-tooth pulley.](assets/pulley-20t.webp)
*Project CAD render of the 20-tooth pulley.*

![Project CAD render of the 60-tooth pulley.](assets/pulley-60t.webp)
*Project CAD render of the 60-tooth pulley.*

## Built by SMB Robotics

This project was built and tested by [SMB Robotics](https://smbrobotic.com/), an engineering team in Pakistan. Browse more open builds in our [ESP32 project ideas we have actually built](https://smbrobotic.com/esp32-project-ideas/). Need a custom version? See our [custom robotics services](https://smbrobotic.com/custom-robotics-services/) and [custom PCB design services](https://smbrobotic.com/custom-pcb-design-services/).
