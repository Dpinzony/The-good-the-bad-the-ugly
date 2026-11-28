#include <WiFi.h>
#include <WebServer.h>

// Credenciales de la red Wi-Fi que creará el carro
const char* ssid = "ESP32S3-Carro";
const char* password = "password123"; // Mínimo 8 caracteres

WebServer server(80);
char command = 'S';

// Pines de Motores para ESP32-S3
const int ENA = 10, IN1 = 11, IN2 = 12;
const int ENB = 15, IN3 = 13, IN4 = 14;

// Pines de Sensores (Izquierdo, Central, Derecho) para ESP32-S3
const int trigL = 4, echoL = 5;
const int trigC = 6, echoC = 7;
const int trigR = 8, echoR = 9;

// Interfaz Web HTML + CSS + JS (Almacenada en la memoria de la placa)
const char* html_page = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
  <style>
    body { display: flex; flex-direction: column; align-items: center; justify-content: center; height: 100vh; background-color: #222; margin: 0; }
    .row { display: flex; justify-content: center; width: 100%; }
    button { width: 80px; height: 80px; margin: 10px; font-size: 24px; border-radius: 15px; border: none; background-color: #4CAF50; color: white; touch-action: manipulation; }
    button:active { background-color: #45a049; }
  </style>
</head>
<body>
  <div class="row">
    <button onmousedown="sendCmd('F')" onmouseup="sendCmd('S')" ontouchstart="sendCmd('F')" ontouchend="sendCmd('S')">▲</button>
  </div>
  <div class="row">
    <button onmousedown="sendCmd('L')" onmouseup="sendCmd('S')" ontouchstart="sendCmd('L')" ontouchend="sendCmd('S')">◄</button>
    <button onmousedown="sendCmd('S')" ontouchstart="sendCmd('S')" style="background-color: #f44336;">■</button>
    <button onmousedown="sendCmd('R')" onmouseup="sendCmd('S')" ontouchstart="sendCmd('R')" ontouchend="sendCmd('S')">►</button>
  </div>
  <div class="row">
    <button onmousedown="sendCmd('B')" onmouseup="sendCmd('S')" ontouchstart="sendCmd('B')" ontouchend="sendCmd('S')">▼</button>
  </div>
  <script>
    function sendCmd(cmd) {
      fetch('/' + cmd);
    }
  </script>
</body>
</html>
)rawliteral";

void setup() {
  Serial.begin(115200);

  // Configuración de pines de motores
  pinMode(ENA, OUTPUT); pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(ENB, OUTPUT); pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  
  // Configuración de pines de sensores
  pinMode(trigL, OUTPUT); pinMode(echoL, INPUT);
  pinMode(trigC, OUTPUT); pinMode(echoC, INPUT);
  pinMode(trigR, OUTPUT); pinMode(echoR, INPUT);

  // Iniciar Punto de Acceso Wi-Fi
  Serial.println("Configurando Punto de Acceso Wi-Fi...");
  WiFi.softAP(ssid, password);
  Serial.print("Conéctate a la red Wi-Fi y abre esta IP en el navegador: ");
  Serial.println(WiFi.softAPIP()); // Por defecto suele ser 192.168.4.1

  // Rutas del servidor Web
  server.on("/", []() { server.send(200, "text/html", html_page); });
  server.on("/F", []() { command = 'F'; server.send(200, "text/plain", "Adelante"); });
  server.on("/B", []() { command = 'B'; server.send(200, "text/plain", "Atras"); });
  server.on("/L", []() { command = 'L'; server.send(200, "text/plain", "Izquierda"); });
  server.on("/R", []() { command = 'R'; server.send(200, "text/plain", "Derecha"); });
  server.on("/S", []() { command = 'S'; server.send(200, "text/plain", "Stop"); });

  server.begin();
}

float getDistance(int trig, int echo) {
  digitalWrite(trig, LOW); delayMicroseconds(2);
  digitalWrite(trig, HIGH); delayMicroseconds(10);
  digitalWrite(trig, LOW);
  long duration = pulseIn(echo, HIGH, 30000); 
  if (duration == 0) return 999.0;
  return (duration * 0.0343) / 2;
}

void moveForward() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW); analogWrite(ENA, 200);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW); analogWrite(ENB, 200);
}
void moveBackward() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH); analogWrite(ENA, 200);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH); analogWrite(ENB, 200);
}
void turnLeft() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH); analogWrite(ENA, 150);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW); analogWrite(ENB, 150);
}
void turnRight() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW); analogWrite(ENA, 150);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH); analogWrite(ENB, 150);
}
void stopCar() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, LOW); analogWrite(ENA, 0);
  digitalWrite(IN3, LOW); digitalWrite(IN4, LOW); analogWrite(ENB, 0);
}

void loop() {
  server.handleClient(); // Atender peticiones HTTP de la página web

  // Leer sensor central para seguridad
  float distC = getDistance(trigC, echoC);

  // Lógica de seguridad frontal
  if (distC < 15.0 && command == 'F') {
    stopCar();
    command = 'S';
    Serial.println("Obstáculo frontal! Vehículo detenido.");
  } else {
    // Ejecutar movimiento
    switch(command) {
      case 'F': moveForward(); break;
      case 'B': moveBackward(); break;
      case 'L': turnLeft(); break;
      case 'R': turnRight(); break;
      case 'S': stopCar(); break;
    }
  }
}