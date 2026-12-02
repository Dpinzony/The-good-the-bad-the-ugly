#include <WiFi.h>
#include <WebServer.h>
#include <vector>
#include <queue>
#include <algorithm>
#include <climits>

// ============================================================
// 1. PINOUT DEFINITIVO ESP32-S3 SUPERMINI
// ============================================================
// Driver DRV8833 (Conectar pin EEP del DRV8833 fijo a 3V3)
const int IN1 = 4;   // GP4  -> Motor Izquierdo Adelante
const int IN2 = 5;   // GP5  -> Motor Izquierdo Atrás
const int IN3 = 10;  // GP10 -> Motor Derecho Adelante
const int IN4 = 11;  // GP11 -> Motor Derecho Atrás

// Sensores Ultrasónicos HC-SR04 (Usar divisor de voltaje 5V->3.3V en ECHO)
const int trigC = 1,  echoC = 2;   // Sensor Central
const int trigL = 8,  echoL = 9;   // Sensor Izquierdo
const int trigR = 12, echoR = 13;  // Sensor Derecho

// ============================================================
// 2. RED WI-FI Y SERVIDOR WEB
// ============================================================
const char* ssid = "ESP32-Carro-Rescate";
const char* password = "password123";
WebServer server(80);

// ============================================================
// 3. CALIBRACIÓN FÍSICA Y PWM (Ajustar en pista real)
// ============================================================
const int FREQ_PWM         = 20000; // 20 kHz (silencioso)
const int RES_PWM          = 8;     // 0 a 255
const int PWM_KICKSTART    = 255;   // Impulso inicial al 100% para vencer fricción
const int PWM_CRUCERO      = 230;   // Velocidad normal de avance
const int PWM_CORRECCION   = 155;   // Velocidad reducida de un lado al centrarse en pasillo
const int TIEMPO_KICK_MS   = 45;    // Duración del impulso inicial (ms)

const int DESFASE_RECTO    = 60;    // ms entre arranque de motor izq y der
const int DESFASE_GIRO     = 90;    // ms entre arranque al girar

// Tiempos medidos en el piso real del laberinto
const unsigned long TIEMPO_CELDA_MS    = 550; // ms para recorrer 1 celda recta
const unsigned long TIEMPO_GIRO_90_MS  = 380; // ms para girar 90° en su eje
const unsigned long TIEMPO_GIRO_180_MS = 740; // ms para girar 180°

// Umbrales de sensores (en cm)
const float UMBRAL_OBSTACULO_CELDA_CM = 25.0f; // Detecta si la celda siguiente está bloqueada
const float DIST_PARADA_EMERGENCIA_CM = 12.0f; // Frenado de seguridad frente a pared/obstáculo
const float DIST_CENTRADO_LATERAL_CM  = 11.0f; // Corrige trayectoria si se acerca a pared lateral

// Pesos de A* proporcionales al tiempo real (ms / 10)
const int COSTO_AVANZAR  = TIEMPO_CELDA_MS / 10;
const int COSTO_GIRO_90  = TIEMPO_GIRO_90_MS / 10;
const int COSTO_GIRO_180 = TIEMPO_GIRO_180_MS / 10;

// ============================================================
// 4. MAPA DEL LABERINTO CONOCIDO (0 = libre, 1 = pared)
// ============================================================
const int FILAS = 6;
const int COLS  = 6;

const int MAPA_ORIGINAL[FILAS][COLS] = {
  {0, 0, 0, 0, 0, 0},
  {0, 1, 1, 1, 1, 0},
  {0, 0, 0, 0, 1, 0},
  {1, 1, 1, 0, 1, 0},
  {0, 0, 0, 0, 0, 0},
  {0, 1, 1, 1, 1, 0}
};

int laberinto[FILAS][COLS];

// Direcciones: 0=Norte, 1=Este, 2=Sur, 3=Oeste
const int df[4] = {-1, 0, 1, 0};
const int dc[4] = {0, 1, 0, -1};

struct Estado { int f, c, dir; };

const Estado ESTADO_INICIO = {0, 0, 1}; // Punto A: (0,0) mirando al Este
const int META_F = 5, META_C = 5;       // Punto B: (5,5)

// ============================================================
// 5. VARIABLES DE ESTADO Y SENSORES
// ============================================================
char command = 'S';
char currentMotion = 'S';
bool autoMode = false;
bool misionPendiente = false;

int motorLeftDir = 0;
int motorRightDir = 0;

float distL = 999.0f, distC = 999.0f, distR = 999.0f;
unsigned long lastPingTime = 0;
int sensorTurn = 0;

// ============================================================
// 6. INTERFAZ WEB
// ============================================================
const char* html_page = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
  <title>Carro Rescate A*</title>
  <style>
    body { display: flex; flex-direction: column; align-items: center; justify-content: center; height: 100vh; background: #181818; color: #fff; margin: 0; font-family: sans-serif; }
    .sensors { display: flex; gap: 12px; margin-bottom: 20px; background: #262626; padding: 12px 18px; border-radius: 12px; font-size: 14px; }
    .sensor-box { text-align: center; min-width: 70px; }
    .val { font-size: 18px; font-weight: bold; color: #4fc3f7; display: block; margin-top: 4px; }
    .row { display: flex; justify-content: center; }
    button { width: 78px; height: 78px; margin: 8px; font-size: 26px; border-radius: 15px; border: none; background: #2196F3; color: white; touch-action: manipulation; user-select: none; }
    button:active { background: #0b7dda; }
    .stop { background: #f44336; }
    .mode-btn { width: auto; height: auto; padding: 12px 24px; font-size: 16px; margin-top: 20px; background: #ff9800; }
  </style>
</head>
<body>
  <div class="sensors">
    <div class="sensor-box">IZQ<span id="dL" class="val">--</span></div>
    <div class="sensor-box">CENTRO<span id="dC" class="val">--</span></div>
    <div class="sensor-box">DER<span id="dR" class="val">--</span></div>
  </div>
  <div class="row">
    <button onmousedown="cmd('F')" onmouseup="cmd('S')" ontouchstart="cmd('F')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">▲</button>
  </div>
  <div class="row">
    <button onmousedown="cmd('L')" onmouseup="cmd('S')" ontouchstart="cmd('L')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">◄</button>
    <button class="stop" onclick="cmd('S')">■</button>
    <button onmousedown="cmd('R')" onmouseup="cmd('S')" ontouchstart="cmd('R')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">►</button>
  </div>
  <div class="row">
    <button onmousedown="cmd('B')" onmouseup="cmd('S')" ontouchstart="cmd('B')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">▼</button>
  </div>
  <button id="modeBtn" class="mode-btn" onclick="toggleMode()">Modo: MANUAL</button>
  <script>
    function cmd(c) { fetch('/' + c); }
    function toggleMode() {
      fetch('/mode').then(r => r.text()).then(txt => {
        document.getElementById('modeBtn').innerText = 'Modo: ' + txt;
      });
    }
    setInterval(() => {
      fetch('/dist').then(r => r.json()).then(d => {
        document.getElementById('dL').innerText = (d.L >= 900 ? '---' : d.L + ' cm');
        document.getElementById('dC').innerText = (d.C >= 900 ? '---' : d.C + ' cm');
        document.getElementById('dR').innerText = (d.R >= 900 ? '---' : d.R + ' cm');
      });
    }, 300);
  </script>
</body>
</html>
)rawliteral";

// ============================================================
// 7. SENSORES Y CONTROL DE MOTORES (LEDC + KICKSTART)
// ============================================================
float readUltrasonic(int trig, int echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);
  digitalWrite(trig, HIGH);
  delayMicroseconds(10);
  digitalWrite(trig, LOW);
  long duration = pulseIn(echo, HIGH, 15000);
  if (duration == 0) return 999.0f;
  return (duration * 0.0343f) / 2.0f;
}

void updateSensors() {
  if (millis() - lastPingTime >= 25) {
    lastPingTime = millis();
    if (sensorTurn == 0) distL = readUltrasonic(trigL, echoL);
    else if (sensorTurn == 1) distC = readUltrasonic(trigC, echoC);
    else if (sensorTurn == 2) distR = readUltrasonic(trigR, echoR);
    sensorTurn = (sensorTurn + 1) % 3;
  }
}

bool hayObstaculoFrenteConfirmado() {
  float lecturas[3];
  for (int i = 0; i < 3; i++) {
    lecturas[i] = readUltrasonic(trigC, echoC);
    delay(15);
    server.handleClient();
  }
  std::sort(lecturas, lecturas + 3);
  distC = lecturas[1];
  return distC < UMBRAL_OBSTACULO_CELDA_CM;
}

void setMotorLeft(int dir, int speed = PWM_CRUCERO) {
  if (dir > 0) {
    ledcWrite(IN2, 0);
    if (motorLeftDir <= 0) { // Estaba detenido o en reversa: aplica kickstart
      ledcWrite(IN1, PWM_KICKSTART);
      delay(TIEMPO_KICK_MS);
    }
    ledcWrite(IN1, speed);
  } else if (dir < 0) {
    ledcWrite(IN1, 0);
    if (motorLeftDir >= 0) {
      ledcWrite(IN2, PWM_KICKSTART);
      delay(TIEMPO_KICK_MS);
    }
    ledcWrite(IN2, speed);
  } else {
    ledcWrite(IN1, 0);
    ledcWrite(IN2, 0);
  }
  motorLeftDir = dir;
}

void setMotorRight(int dir, int speed = PWM_CRUCERO) {
  if (dir > 0) {
    ledcWrite(IN4, 0);
    if (motorRightDir <= 0) { // Estaba detenido o en reversa: aplica kickstart
      ledcWrite(IN3, PWM_KICKSTART);
      delay(TIEMPO_KICK_MS);
    }
    ledcWrite(IN3, speed);
  } else if (dir < 0) {
    ledcWrite(IN3, 0);
    if (motorRightDir >= 0) {
      ledcWrite(IN4, PWM_KICKSTART);
      delay(TIEMPO_KICK_MS);
    }
    ledcWrite(IN4, speed);
  } else {
    ledcWrite(IN3, 0);
    ledcWrite(IN4, 0);
  }
  motorRightDir = dir;
}

void stopMotorsNow() {
  setMotorLeft(0);
  setMotorRight(0);
  currentMotion = 'S';
}

void executeMotion(char target) {
  if (target == currentMotion) return;

  if (currentMotion != 'S' && target != 'S') {
    stopMotorsNow();
    delay(50);
  }

  switch (target) {
    case 'F':
      setMotorLeft(1);
      delay(DESFASE_RECTO);
      setMotorRight(1);
      break;
    case 'B':
      setMotorLeft(-1);
      delay(DESFASE_RECTO);
      setMotorRight(-1);
      break;
    case 'L':
      setMotorRight(1);
      delay(DESFASE_GIRO);
      setMotorLeft(-1);
      break;
    case 'R':
      setMotorLeft(1);
      delay(DESFASE_GIRO);
      setMotorRight(-1);
      break;
    case 'S':
    default:
      stopMotorsNow();
      break;
  }
  currentMotion = target;
}

bool esperarInteractivo(unsigned long ms) {
  unsigned long t0 = millis();
  while (millis() - t0 < ms) {
    server.handleClient();
    updateSensors();
    if (!autoMode) {
      stopMotorsNow();
      return false;
    }
    delay(2);
  }
  return true;
}

// ============================================================
// 8. ALGORITMO A* ORIENTADO (OPTIMIZADO POR TIEMPO)
// ============================================================
struct Nodo {
  int f, c, dir, g, fScore;
  bool operator>(const Nodo& o) const { return fScore > o.fScore; }
};

enum TipoAccion { AVANZAR, GIRAR_DERECHA, GIRAR_IZQUIERDA, MEDIA_VUELTA };
struct Comando { TipoAccion accion; int cantidad; };

bool enRango(int f, int c) { return f >= 0 && f < FILAS && c >= 0 && c < COLS; }

int heuristica(int f, int c, int mF, int mC) {
  return (abs(f - mF) + abs(c - mC)) * COSTO_AVANZAR;
}

int costoDeGiro(int dActual, int dNueva) {
  int diff = (dNueva - dActual + 4) % 4;
  if (diff == 0) return 0;
  if (diff == 1 || diff == 3) return COSTO_GIRO_90;
  return COSTO_GIRO_180;
}

std::vector<Comando> planificarRutaAStar(Estado inicio, int mF, int mC) {
  static int gCost[FILAS][COLS][4];
  static Estado padre[FILAS][COLS][4];

  for (int f = 0; f < FILAS; f++)
    for (int c = 0; c < COLS; c++)
      for (int d = 0; d < 4; d++) {
        gCost[f][c][d] = INT_MAX;
        padre[f][c][d] = {-1, -1, -1};
      }

  std::priority_queue<Nodo, std::vector<Nodo>, std::greater<Nodo>> abiertos;
  gCost[inicio.f][inicio.c][inicio.dir] = 0;
  abiertos.push({inicio.f, inicio.c, inicio.dir, 0, heuristica(inicio.f, inicio.c, mF, mC)});

  Estado metaAlcanzada = {-1, -1, -1};

  while (!abiertos.empty()) {
    Nodo act = abiertos.top();
    abiertos.pop();
    if (act.g > gCost[act.f][act.c][act.dir]) continue;

    if (act.f == mF && act.c == mC) {
      metaAlcanzada = {act.f, act.c, act.dir};
      break;
    }

    for (int nd = 0; nd < 4; nd++) {
      int nf = act.f + df[nd];
      int nc = act.c + dc[nd];
      if (!enRango(nf, nc) || laberinto[nf][nc] == 1) continue;

      int ng = act.g + costoDeGiro(act.dir, nd) + COSTO_AVANZAR;
      if (ng < gCost[nf][nc][nd]) {
        gCost[nf][nc][nd] = ng;
        padre[nf][nc][nd] = {act.f, act.c, act.dir};
        abiertos.push({nf, nc, nd, ng, ng + heuristica(nf, nc, mF, mC)});
      }
    }
  }

  std::vector<Comando> comandos;
  if (metaAlcanzada.f == -1) return comandos;

  std::vector<Estado> ruta;
  Estado cur = metaAlcanzada;
  while (cur.f != -1) {
    ruta.push_back(cur);
    cur = padre[cur.f][cur.c][cur.dir];
  }
  std::reverse(ruta.begin(), ruta.end());

  for (size_t i = 0; i + 1 < ruta.size(); i++) {
    int diff = (ruta[i + 1].dir - ruta[i].dir + 4) % 4;
    if (diff == 1)      comandos.push_back({GIRAR_DERECHA, 1});
    else if (diff == 3) comandos.push_back({GIRAR_IZQUIERDA, 1});
    else if (diff == 2) comandos.push_back({MEDIA_VUELTA, 1});

    if (!comandos.empty() && comandos.back().accion == AVANZAR) {
      comandos.back().cantidad++;
    } else {
      comandos.push_back({AVANZAR, 1});
    }
  }
  return comandos;
}

// ============================================================
// 9. MANIOBRAS DE NAVEGACIÓN (Con centrado lateral proporcional)
// ============================================================
int avanzarUnaCelda(bool frenarAlFinal) {
  executeMotion('F');

  unsigned long t0 = millis();
  while (millis() - t0 < TIEMPO_CELDA_MS) {
    server.handleClient();
    updateSensors();

    if (!autoMode) {
      stopMotorsNow();
      return 0;
    }

    if (distC < DIST_PARADA_EMERGENCIA_CM) {
      stopMotorsNow();
      if (millis() - t0 < (TIEMPO_CELDA_MS * 65) / 100) return -1;
      return 1;
    }

    // Corrección suave reduciendo PWM del lado opuesto (sin apagar ni re-disparar kickstart)
    if (distL < DIST_CENTRADO_LATERAL_CM && distL < distR) {
      setMotorLeft(1, PWM_CRUCERO);
      setMotorRight(1, PWM_CORRECCION);
    } else if (distR < DIST_CENTRADO_LATERAL_CM && distR < distL) {
      setMotorLeft(1, PWM_CORRECCION);
      setMotorRight(1, PWM_CRUCERO);
    } else {
      setMotorLeft(1, PWM_CRUCERO);
      setMotorRight(1, PWM_CRUCERO);
    }

    delay(5);
  }

  if (frenarAlFinal) {
    stopMotorsNow();
    if (!esperarInteractivo(60)) return 0;
  }
  return 1;
}

bool ejecutarGiro(char dirGiro, unsigned long duracionMs) {
  executeMotion(dirGiro);
  if (!esperarInteractivo(duracionMs)) return false;
  stopMotorsNow();
  return esperarInteractivo(80);
}

void reiniciarMapa() {
  memcpy(laberinto, MAPA_ORIGINAL, sizeof(MAPA_ORIGINAL));
}

void ejecutarMisionAStar() {
  reiniciarMapa();
  Estado actual = ESTADO_INICIO;
  Serial.println("[MISION] Iniciando recorrido A*...");

  while (autoMode && (actual.f != META_F || actual.c != META_C)) {
    std::vector<Comando> plan = planificarRutaAStar(actual, META_F, META_C);

    if (plan.empty()) {
      stopMotorsNow();
      Serial.println("[ALERTA] Sin ruta libre hacia la meta.");
      autoMode = false;
      return;
    }

    bool rutaInterrumpida = false;

    for (const auto& cmd : plan) {
      if (!autoMode) { stopMotorsNow(); return; }

      if (cmd.accion == GIRAR_DERECHA) {
        if (!ejecutarGiro('R', TIEMPO_GIRO_90_MS)) return;
        actual.dir = (actual.dir + 1) % 4;
      }
      else if (cmd.accion == GIRAR_IZQUIERDA) {
        if (!ejecutarGiro('L', TIEMPO_GIRO_90_MS)) return;
        actual.dir = (actual.dir + 3) % 4;
      }
      else if (cmd.accion == MEDIA_VUELTA) {
        if (!ejecutarGiro('R', TIEMPO_GIRO_180_MS)) return;
        actual.dir = (actual.dir + 2) % 4;
      }
      else if (cmd.accion == AVANZAR) {
        for (int paso = 0; paso < cmd.cantidad; paso++) {
          int sigF = actual.f + df[actual.dir];
          int sigC = actual.c + dc[actual.dir];

          if (hayObstaculoFrenteConfirmado()) {
            stopMotorsNow();
            if (enRango(sigF, sigC)) {
              laberinto[sigF][sigC] = 1;
              Serial.printf("[OBSTACULO] Bloqueo en (%d,%d). Replanificando...\n", sigF, sigC);
            }
            rutaInterrumpida = true;
            break;
          }

          bool ultimoPaso = (paso == cmd.cantidad - 1);
          int resultado = avanzarUnaCelda(ultimoPaso);

          if (resultado == 0) return;
          if (resultado == -1) {
            if (enRango(sigF, sigC)) laberinto[sigF][sigC] = 1;
            Serial.printf("[OBSTACULO EN MARCHA] Bloqueo en (%d,%d). Replanificando...\n", sigF, sigC);
            rutaInterrumpida = true;
            break;
          }

          actual.f = sigF;
          actual.c = sigC;
          Serial.printf("[POS] (%d,%d) dir=%d\n", actual.f, actual.c, actual.dir);
        }
      }

      if (rutaInterrumpida) break;
    }
  }

  stopMotorsNow();
  if (actual.f == META_F && actual.c == META_C) {
    Serial.println("[EXITO] Vehiculo llego al punto B.");
  }
  autoMode = false;
}

// ============================================================
// 10. SETUP Y LOOP PRINCIPAL
// ============================================================
void setup() {
  Serial.begin(115200);

  // Configurar PWM por hardware LEDC en los pines de motor
  ledcAttach(IN1, FREQ_PWM, RES_PWM);
  ledcAttach(IN2, FREQ_PWM, RES_PWM);
  ledcAttach(IN3, FREQ_PWM, RES_PWM);
  ledcAttach(IN4, FREQ_PWM, RES_PWM);

  pinMode(trigL, OUTPUT); pinMode(echoL, INPUT);
  pinMode(trigC, OUTPUT); pinMode(echoC, INPUT);
  pinMode(trigR, OUTPUT); pinMode(echoR, INPUT);

  stopMotorsNow();
  reiniciarMapa();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, password);
  WiFi.setTxPower(WIFI_POWER_8_5dBm); // Estabilidad de antena en SuperMini

  Serial.print("IP del carro: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", []() { server.send(200, "text/html", html_page); });
  server.on("/F", []() { autoMode = false; command = 'F'; server.send(200, "text/plain", "OK"); });
  server.on("/B", []() { autoMode = false; command = 'B'; server.send(200, "text/plain", "OK"); });
  server.on("/L", []() { autoMode = false; command = 'L'; server.send(200, "text/plain", "OK"); });
  server.on("/R", []() { autoMode = false; command = 'R'; server.send(200, "text/plain", "OK"); });
  server.on("/S", []() { autoMode = false; command = 'S'; server.send(200, "text/plain", "OK"); });

  server.on("/mode", []() {
    autoMode = !autoMode;
    command = 'S';
    stopMotorsNow();
    if (autoMode) misionPendiente = true;
    server.send(200, "text/plain", autoMode ? "AUTONOMO" : "MANUAL");
  });

  server.on("/dist", []() {
    String json = "{\"L\":" + String(distL, 0) + ",\"C\":" + String(distC, 0) + ",\"R\":" + String(distR, 0) + "}";
    server.send(200, "application/json", json);
  });

  server.begin();
}

void loop() {
  server.handleClient();
  updateSensors();

  if (autoMode && misionPendiente) {
    misionPendiente = false;
    ejecutarMisionAStar();
  } else if (!autoMode) {
    char desiredMotion = command;
    if (command == 'F' && distC < 18.0f)      desiredMotion = 'S';
    else if (command == 'L' && distL < 14.0f) desiredMotion = 'S';
    else if (command == 'R' && distR < 14.0f) desiredMotion = 'S';
    executeMotion(desiredMotion);
  }
}