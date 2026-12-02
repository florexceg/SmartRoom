# SmartRoom — IoT Monitoring & Security System

An ESP32-based IoT prototype designed for real-time
environmental monitoring, intrusion detection, and
context-aware room automation.

The system integrates embedded hardware with MQTT cloud
communication and an interactive web dashboard.

## Key Features

- Real-time smoke and gas monitoring using MQ-2
- IR-based intrusion detection
- Ambient light monitoring using LDR
- Three configurable room operating modes
- Live sensor telemetry through MQTT
- Remote mode control through a web dashboard
- Visual and audible browser alerts
- Session-based alert history
- Live sensor activity charts
- ESP32 Wi-Fi and MQTT connection monitoring
- Local status display using I2C LCD

## System Architecture

```mermaid
flowchart TD
    A[MQ-2 Smoke Sensor] --> D[ESP32]
    B[IR Sensor] --> D
    C[LDR Sensor] --> D
    D --> E[LED Indicator]
    D --> F[I2C LCD]
    D <-->|MQTT over Wi-Fi| G[EMQX Cloud]
    G <-->|Secure WebSocket| H[Web Dashboard]
    H --> I[Live Telemetry]
    H --> J[Alert Notifications]
    H --> K[Room Mode Control]
```

## Hardware Components

| Component | Purpose |
|---|---|
| ESP32 | Main microcontroller and Wi-Fi communication |
| MQ-2 | Smoke and gas sensing |
| IR Sensor | Intrusion detection |
| LDR | Ambient light monitoring |
| LED | Visual alert indication |
| I2C LCD | Local readings and mode display |
| Resistors | Current limiting and voltage division |

## Hardware Connections

| Component | ESP32 GPIO |
|---|---|
| MQ-2 Analog Output | GPIO 34 |
| IR Sensor Output | GPIO 27 |
| LDR Voltage Divider | GPIO 35 |
| Alert LED | GPIO 26 |
| LCD SDA | GPIO 21 |
| LCD SCL | GPIO 22 |

![Hardware Connections](images/hardware-connections.jpg)

## Operating Modes

| Feature | Normal | Meeting | Vacation |
|---|---|---|---|
| Smoke Monitoring | Enabled | Enabled | Enabled |
| Intrusion Detection | Disabled | Enabled | Enabled |
| Light Monitoring | Disabled | Disabled | After 6:30 PM IST |

Vacation mode is designed to identify lights that may
have been left switched on during evening hours.

## Technology Stack

### Embedded Systems
- ESP32
- Sensor interfacing
- ADC and GPIO
- I2C communication
- Wi-Fi connectivity

### IoT & Cloud
- MQTT protocol
- EMQX Cloud
- Secure WebSocket (WSS)
- JSON telemetry

### Frontend
- HTML5
- CSS3
- Vanilla JavaScript
- MQTT.js
- Canvas API
- Web Audio API

## MQTT Communication

| Topic | Function |
|---|---|
| smartroom/sensors | Sensor telemetry |
| smartroom/mode | Remote mode commands |
| smartroom/alerts | Sensor alert events |
| smartroom/status | Device connectivity status |

The dashboard subscribes to sensor, alert and status
topics and publishes mode commands with QoS 1.

## Web Dashboard

The dashboard provides a centralized interface for
monitoring room conditions, controlling operating
modes and reviewing sensor activity.

![Dashboard](images/dashboard.png)

### Alert Notifications

The dashboard generates visual popups and audible
notifications when a new sensor alert is detected.

![Alert Popup](images/alert-popup.png)

## Working Principle

1. ESP32 receives readings from connected sensors.
2. Sensor inputs are evaluated according to the
   selected operating mode.
3. Alert conditions activate the LED indicator.
4. Sensor readings and events are transmitted
   to EMQX Cloud through MQTT.
5. The web dashboard receives and visualizes
   live telemetry through secure WebSockets.
6. Users can remotely change room operating modes.
7. The ESP32 receives the corresponding MQTT command.

## Running the Dashboard

1. Clone or download this repository.
2. Open index.html in a modern web browser.
3. Open Connection Settings.
4. Enter your MQTT broker host, port and credentials.
5. Connect to the broker.
6. Ensure the ESP32 publishes compatible sensor data.

The dashboard displays actual received MQTT data
rather than simulated sensor readings.

## Security

- Secure WebSocket communication
- Broker authentication
- Restricted MQTT topic permissions recommended
- No hardcoded passwords in frontend source code

## Future Enhancements

- Persistent sensor data storage
- Mobile push notifications
- Historical analytics
- Energy consumption monitoring
- Dedicated mobile application

## Project Scope

Educational IoT monitoring and automation prototype.
Not intended to replace certified fire detection
or professional security systems.
