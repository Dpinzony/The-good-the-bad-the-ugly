## THE BAD
This whas the first intent of create a AI robot with the hability of solve a maze by itself, but, it only worked once and then never again.

## Desing problems
* The first problem was apear with the L298N module, we have never worked with it and it have some little issues like: 
    * If the screws weren't tightened properly or the wires used were too thin, they would often come loose—causing the module, or sometimes the motors, to disconnect.
    * The electrical consume was a really headache, beacause it's make the ESP reset a couple of times before we separate the circuits.
    * It was really big, and even when we use a big car chasis, the use of jumpers was really cumbersome, and we need to use it because of the module.
* The second issue concerned the batteries; they were not sufficient to power the entire circuitr (ESP, L298N, motors and sensors) on their own.
* The screws we used to secure certain parts, sush as the baterry holder and the motores, were very long, which limited mobility.

## Advices 
* Use 2 circuits: one for the ESP, and another for the module, the motors, and the sensors. Each of them must have its own power supply, no bigger than 5V to not burn any component.
* To avoid the problems with the screws in the L298N module, every wire you use in the blue and green part of it, are the same width each of them.
* To avoid the problem with the length of the screws and the chassis, try to not use screws that are more than 3mm longer than needed.

## Schematic
* If you want to do your own version of "The bad", in the next schematic you will find how the connections are made.

![Schematic of the sistem](./Schematic.png)

* And how "The bad" Look while we were building it.

![Image of "the bad"](./The%20bad.jpeg)