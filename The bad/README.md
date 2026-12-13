## THE BAD
This was the first attempt to create an AI robot with the ability to solve a maze by itself, but, it only worked once and never worked again.

## Desing problems
* The first problem apepared with the L298N module; we had never worked with it and it had a few minor issues, such as: 
    * If the screws weren't tightened properly or the wires used were too thin, they would often come loose—causing the module, or sometimes the motors, to disconnect.
    * The power consumption was a real headache, beacause it made the ESP reset a couple of times before we separated the circuits.
    * It was quite big, and even though we use a large car chassis, ussing jumper wires was really cumbersome, and we had to use them because of the module.
* The second issue concerned the batteries; they were not sufficient to power the entire circuitry (ESP32-S3, L298N, motors and sensors) on their own.
* The screws we used to secure certain parts, sush as the battery holder and the motors, were very long, which limited mobility.

## Advices 
* Use 2 circuits: one for the ESP, and another for the module, the motors, and the sensors. Each of them must have its own power supply, no bigger than 5V to not burn any component.
* To avoid the problems with the screws in the L298N module, every wire you use in the blue and green part of it, are the same width each of them.
* To avoid the problem with the length of the screws and the chassis, try to not use screws that are more than 3mm longer than needed.

## COMPONENTS USED
| Component | Quantity | Role in the Project |
| :--- | :---: | :--- |
| ESP32-S3 | 1 | Main microcontroller of the robot |
| L298N Module | 1 | Dual DC motor driver |
| HC-SR04 Sensor | 3 | Ultrasonic sensors for obstacle detection |
| Yellow DC Gear Motors | 2 | Chassis traction and movement |
| AA Batteries | 4 | Main power supply |



## Schematic
* If you want to do your own version of "The bad", in the next schematic you will find how the connections are made.

![Schematic of the sistem](./Schematic.png)

* And how "The bad" Look while we were building it.

![Image of "the bad"](./The%20bad.jpeg)