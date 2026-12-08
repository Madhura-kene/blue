# BLue
## ESP32-C3 Based Quadruped Robotic System

**QuadrupedFull** is an embedded robotics project designed to develop a four-legged walking robot using an ESP32-C3 Mini microcontroller, PCA9685 PWM servo driver, and eight servo motors.

The system integrates programmable robotic movements, predefined motion sequences, individual servo calibration, and a wireless web-based control interface. The robot can be operated through a Wi-Fi access point using a standard web browser, eliminating the requirement for a dedicated mobile application.

---

## 1. Project Overview

The primary objective of QuadrupedFull is to develop a compact, programmable quadruped robotic platform capable of performing basic locomotion and predefined motion sequences.

The ESP32-C3 acts as the main controller, while the PCA9685 generates the PWM signals required to control the eight servo motors. A built-in web server provides an interface for controlling the robot wirelessly.

### Key Specifications

| Parameter | Specification |
|---|---|
| Project Name | QuadrupedFull |
| Microcontroller | ESP32-C3 Mini |
| Servo Controller | PCA9685 |
| Number of Servos | 8 |
| Communication | I2C |
| Wireless Connectivity | Wi-Fi Access Point |
| Control Interface | Web Dashboard |
| PWM Frequency | 50 Hz |
| Programming Language | C++ |
| Development Environment | Arduino IDE |

---

## 2. Features

### 2.1 Locomotion

The robot supports the following movement commands:

- Forward movement
- Backward movement
- Left turning
- Right turning
- Stop and return to neutral position

A six-frame alternating trot gait is implemented to coordinate the movement of the four legs.

### 2.2 Programmable Poses and Animations

The firmware includes 28 predefined poses and animations.

| Category | Available Movements |
|---|---|
| Basic Positions | Stand, Rest, Sit, Dead |
| Interactive Movements | Wave, Highfive, Beg, Nod |
| Exercise Movements | Pushup, Stretch, Kick |
| Entertainment | Dance, Swim, Cute, Freaky |
| Body Movements | Worm, Shake, Shrug, Crab |
| Additional Animations | Point, Bow, Scared, March, Sway, Bounce, Faint, Shimmy, Ball |

The animations are implemented using predefined keyframes, with configurable movement durations and repetition counts.

### 2.3 Wireless Web Dashboard

The robot hosts a local web server that provides browser-based control.

Dashboard functionality includes:

- Directional movement controls.
- Selection of predefined poses and animations.
- Individual servo testing.
- Individual leg testing.
- Adjustable servo movement speed.
- Adjustable walking stride.
- Adjustable animation pause duration.
- Real-time operating status.
- Servo calibration settings.

### 2.4 Servo Calibration

The calibration system provides independent configuration for all eight servo motors.

Supported calibration functions include:

- Individual servo angle adjustment.
- Servo direction reversal.
- Per-servo angular offset adjustment.
- Sequential servo testing.
- Individual leg testing.
- Saving calibration parameters to non-volatile memory.
- Restoring default calibration settings.

Calibration parameters are stored using the ESP32 Preferences library.

---

## 3. Hardware Requirements

| Component | Quantity |
|---|---:|
| ESP32-C3 Mini | 1 |
| PCA9685 PWM Servo Driver | 1 |
| Servo Motors | 8 |
| External 5V Power Supply | 1 |
| Quadruped Mechanical Frame | 1 |
| Jumper Wires | As required |

### Software Requirements

- Arduino IDE
- ESP32 Arduino Core
- Adafruit PWM Servo Driver Library

---

## 4. Hardware Connections

### 4.1 ESP32-C3 to PCA9685

| ESP32-C3 Pin | PCA9685 Pin |
|---|---|
| 3V3 | VCC |
| GND | GND |
| GPIO 4 | SDA |
| GPIO 5 | SCL |

### 4.2 External Power Supply

| Power Supply | PCA9685 |
|---|---|
| 5V Positive | V+ |
| Ground | GND |

**Important:** The ESP32-C3, PCA9685, and external servo power supply must share a common ground.

The external power supply must be appropriately rated for the combined current requirements of all eight servos. Servo power must not be drawn directly from the ESP32-C3.

### 4.3 Servo Channel Configuration

| PCA9685 Channel | Servo Position |
|---|---|
| Channel 0 | Front Left Hip |
| Channel 1 | Front Left Knee |
| Channel 2 | Front Right Hip |
| Channel 3 | Front Right Knee |
| Channel 4 | Back Left Hip |
| Channel 5 | Back Left Knee |
| Channel 6 | Back Right Hip |
| Channel 7 | Back Right Knee |

---

## 5. Firmware Installation

### Step 1: Install Arduino IDE

Download and install Arduino IDE:

https://www.arduino.cc/en/software

### Step 2: Install ESP32 Board Support

1. Open Arduino IDE.
2. Navigate to Boards Manager.
3. Search for ESP32.
4. Install the Espressif ESP32 board package.
5. Select the appropriate ESP32-C3 board.

### Step 3: Install Required Library

Open Library Manager and install:

`Adafruit PWM Servo Driver Library`

### Step 4: Upload the Firmware

1. Clone or download this repository.
2. Open `QuadrupedFull.ino`.
3. Connect the ESP32-C3 Mini to your computer.
4. Select the appropriate board and COM port.
5. Upload the firmware.
6. Open Serial Monitor at 115200 baud.

---

## 6. Wireless Operation

QuadrupedFull operates as a Wi-Fi access point.

### Default Network Configuration

| Parameter | Value |
|---|---|
| Network Name (SSID) | Quadruped |
| Password | 12345678 |
| IP Address | 192.168.4.1 |
| Port | 80 |

### Connection Procedure

1. Power on the robot.
2. Open Wi-Fi settings on a smartphone or computer.
3. Connect to the network named `Quadruped`.
4. Enter the configured password.
5. Open a web browser.
6. Navigate to the following address:

`http://192.168.4.1`

The control dashboard will load automatically.

**Security Consideration:** The default Wi-Fi
