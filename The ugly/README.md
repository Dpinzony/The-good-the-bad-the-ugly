## THE UGLY
The second version or our robot, this were functional, and the user can decide if wanted to use it manually or if it should interact with the world by itself.

## The desing
* When we re-design for this second version we change the L298N module for a smaller and easier to use drive, the one we used was the DRV8833 driver.
* Due to the lack of space in the perfboard, we used a breadboard to place this new component, for this reason is why we called this version "The ugly"
* The other important change was the number of batteries used; in the first version we used four 1.5V batteries, but they weren't enough, so to solve this problem, we added two more.
* One problem we didn't expect appeared with the battery holder. For some reason we still don't understand when we put the six batteries in it, the circuit didn't have enough power to work properly; however, when we removed the last battery and completed the circuit with a wire, it worked amazingly.
* The way the robot interacted with us was through a Web Interface. The robot generates its own WiFi network, whose name and password you can specify in the code. When you connect to this network, you can access the ip addres of the page, where you'll find five buttons: four for directions and one to change the way the robot interact with the world. The default mode lets you drive the robot manually, while the second mode allows the robot to navigate  based on its own perception of the enviroment using the signals received from the three sensors.

## Advice
* In this case we advise you to follow the same advice we gave in the advice section of the previous version, "The Bad."
* Make sure you have enough space on your perfboard if you want to replace any components.

## Components used
| Component | Quantity | Role in the Project |
| :--- | :---: | :--- |
| ESP32-S3 | 1 | Main microcontroller of the robot |
| DRV8833 Motor Driver | 1 | Dual DC motor driver |
| HC-SR04 Sensor | 3 | Ultrasonic sensors for obstacle detection |
| Yellow DC Gear Motors | 2 | Chassis traction and movement |
| AA Batteries | 6 | Main power supply |


## Schematic

![Schematic of "The Ugly"](./Schematic.png)

## The Ugly working
[Demonstration of the robot](./The%20ugly.gif)