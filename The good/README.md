## THE GOOD
This is the final and best version of the robot we could create with the time and resources we had. It is smaller, yet it has the same power and greater capabilities than the previous one.

## THE DESING
* We redesigned the circuit to use a smaller ESP32 microcontroller—the ESP32-S3 SuperMini—which allowed us to save a lot of space. Pairing it with the DRV8833 driver resulted in the perfect combination for a compact and powerful microrobot. 

* This version could be further refined by replacing the HC-SR04 sensors with LiDAR sensors. Additionally, instead of using a perforated copper-clad board, you could design a custom PCB for this project—something we couldn't do due to a lack of time.

* Due to current fluctuations from the batteries, we replaced them with a power bank for more stable power delivery.

## COMPONENTS USED
| Component | Quantity | Role in the Project |
| :--- | :---: | :--- |
| ESP32-S3 SuperMini | 1 | Main microcontroller of the robot |
| DRV8833 Motor Driver | 1 | Dual DC motor driver |
| HC-SR04 Sensor | 3 | Ultrasonic sensors for obstacle detection |
| Yellow DC Gear Motors | 2 | Chassis traction and movement |
| Power Bank | 1 | Main power supply |

## SCHEMATIC

![schematic of "the good"](./the-good-schematic.png)
Circuit Schematic: https://app.cirkitdesigner.com/project/faee43c4-f980-441b-9029-a57384016318

## THE FINAL VERSION
![The good after solding](./The_good_after_solding.jpeg)
