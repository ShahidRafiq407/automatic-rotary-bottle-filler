# Automatic Rotary Bottle Filler

STM32 prototype that indexes bottles under a nozzle, checks bottle presence and runs a timed fill before moving to the next position.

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
