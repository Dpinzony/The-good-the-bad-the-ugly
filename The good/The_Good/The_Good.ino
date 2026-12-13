#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_system.h>
#include <vector>
#include <queue>
#include <algorithm>
#include <climits>

// Estructuras globales declaradas al inicio para el preprocesador de Arduino IDE
struct Estado { int f, c, dir; };

struct Nodo {
  int f, c, dir, g, fScore;
  bool operator>(const Nodo& o) const { return fScore > o.fScore; }
};

enum TipoAccion { AVANZAR, GIRAR_DERECHA, GIRAR_IZQUIERDA, MEDIA_VUELTA };
struct Comando { TipoAccion accion; int cantidad; };

struct RegistroPaso {
  Estado posAnterior;
  int celdaModificadaF;
  int celdaModificadaC;
};

Estado posActual = {0, 0, 1};
Estado estadoInicioConfig = {0, 0, 1};
std::vector<RegistroPaso> historialPasos;

Preferences prefs;

// ============================================================
// 1. PINOUT DEFINITIVO ESP32-S3 SUPERMINI
// ============================================================
const int IN1 = 4;   // GP4  -> Motor Izquierdo Adelante
const int IN2 = 5;   // GP5  -> Motor Izquierdo Atrás
const int IN3 = 10;  // GP10 -> Motor Derecho Adelante
const int IN4 = 11;  // GP11 -> Motor Derecho Atrás

const int trigC = 1,  echoC = 2;   // Sensor Central
const int trigL = 8,  echoL = 9;   // Sensor Izquierdo
const int trigR = 12, echoR = 13;  // Sensor Derecho

// ============================================================
// 2. RED WI-FI Y SERVIDOR WEB
// ============================================================
const char* ssid = "ESP32-Carro-Mapeo";
const char* password = "password123";
WebServer server(80);

// ============================================================
// 3. PARÁMETROS INDEPENDIENTES CONFIGURABLES (GUARDADOS EN FLASH)
// ============================================================
const int FREQ_PWM         = 20000;
const int RES_PWM          = 8;
const int PWM_KICKSTART    = 255;
const int TIEMPO_KICK_MS   = 80;

int pwmCruceroIzq          = 230;
int pwmCruceroDer          = 230;
int factorCorreccionPct    = 85;
int desfaseRectoMs         = 0;

unsigned long tiempoCeldaMs      = 550;
unsigned long tiempoGiro90IzqMs  = 360;
unsigned long tiempoGiro90DerMs  = 360;
unsigned long tiempoGiro180Ms    = 700;
unsigned long tiempoPausaPasoMs  = 1000; // Pausa de 1 segundo configurable entre acciones

float distSensorFrontalCm        = 22.0f;
float distSensorIzqCm            = 17.0f;
float distSensorDerCm            = 16.0f;
float umbralObstaculoCeldaCm     = 28.0f;
float distParadaEmergenciaCm     = 16.0f;

const float ZONA_SEGURIDAD_LATERAL_CM = 9.0f;

int costoAvanzar() { return tiempoCeldaMs / 10; }
int costoGiro90()  { return ((tiempoGiro90IzqMs + tiempoGiro90DerMs) / 2) / 10; }
int costoGiro180() { return tiempoGiro180Ms / 10; }

int pwmCorregidoIzq() { return (pwmCruceroIzq * factorCorreccionPct) / 100; }
int pwmCorregidoDer() { return (pwmCruceroDer * factorCorreccionPct) / 100; }

// ============================================================
// 4. ESTRUCTURA DEL MAPA DINÁMICO (3x3 a 15x15)
// ============================================================
const int MAX_DIM = 15;
int filasActuales = 6;
int colsActuales  = 6;

const int CELDA_DESCONOCIDA = -1;
const int CELDA_LIBRE       = 0;
const int CELDA_PARED       = 1;

int laberinto[MAX_DIM][MAX_DIM];

const int df[4] = {-1, 0, 1, 0};
const int dc[4] = {0, 1, 0, -1};

// ============================================================
// 5. MODOS, SENSORES, DIAGNÓSTICO DE BATERÍA Y SEÑAL WI-FI
// ============================================================
enum ModoCarro { MODO_MANUAL = 0, MODO_MAPEO = 1, MODO_PAUSA = 2 };
int modoActual = MODO_MANUAL;

bool modoPasoAPaso = false;           // Activa confirmación en cada avance
bool esperandoConfirmacion = false;   // Se activa al terminar de avanzar una casilla
int respuestaConfirmacion = 0;        // 0 = esperando, 1 = OK (Sí), -1 = Mal (Deshacer)

char command = 'S';
char currentMotion = 'S';
bool misionPendiente = false;
char testPendiente = 'N';
String avisoTexto = "";

unsigned long ultimaSenalWeb = 0;

bool alertaBateria = false;
String estadoBateriaTexto = "Batería OK (Estable)";
int wifiRssi = -50;
bool calibracionInicialPendiente = true;

int motorLeftDir = 0;
int motorRightDir = 0;

float distL = 999.0f, distC = 999.0f, distR = 999.0f;
float histL[3] = {999, 999, 999};
float histC[3] = {999, 999, 999};
float histR[3] = {999, 999, 999};
int idxHist = 0;

unsigned long lastPingTime = 0;
int sensorTurn = 0;

// ============================================================
// 6. INTERFAZ WEB (CON PAUSA CONFIGURABLE Y MODO PASO A PASO)
// ============================================================
const char* html_page = R"HTML(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
  <title>Control Carro ESP32 - Mapeo A*</title>
  <style>
    body { display: flex; flex-direction: column; align-items: center; background: #181818; color: #fff; margin: 0; padding: 10px 8px 30px; font-family: sans-serif; }
    .status-bar { display: flex; justify-content: space-between; align-items: center; width: 95%; max-width: 380px; background: #222; border: 1px solid #333; border-radius: 8px; padding: 6px 10px; margin-bottom: 8px; box-sizing: border-box; font-size: 12px; }
    .badge { padding: 3px 7px; border-radius: 6px; font-weight: bold; }
    .bat-ok { background: #1b5e20; color: #a5d6a7; }
    .bat-warn { background: #b71c1c; color: #ffcdd2; animation: pulse 0.9s infinite; }
    .wifi-good { color: #81c784; font-weight: bold; }
    .wifi-mid { color: #ffb74d; font-weight: bold; }
    .wifi-bad { color: #e57373; font-weight: bold; }

    .alert-box { min-height: 36px; width: 95%; max-width: 380px; margin-bottom: 10px; border-radius: 8px; display: flex; align-items: center; justify-content: center; font-weight: bold; font-size: 13px; text-align: center; padding: 6px 10px; box-sizing: border-box; }
    .alert-ok { background: #262626; color: #8bc34a; border: 1px solid #333; }
    .alert-warn { background: #d32f2f; color: #fff; border: 1px solid #ff5252; animation: pulse 0.8s infinite; }
    @keyframes pulse { 0% { opacity: 1; } 50% { opacity: 0.72; } 100% { opacity: 1; } }

    .sensors { display: flex; gap: 12px; margin-bottom: 10px; background: #262626; padding: 8px 14px; border-radius: 12px; font-size: 13px; }
    .sensor-box { text-align: center; min-width: 65px; }
    .val { font-size: 16px; font-weight: bold; color: #4fc3f7; display: block; margin-top: 2px; }

    .grid-wrap { max-width: 95vw; overflow-x: auto; background: #111; padding: 6px; border-radius: 10px; margin-bottom: 10px; border: 1px solid #333; }
    .grid { display: grid; gap: 3px; }
    .cell { width: 28px; height: 28px; border-radius: 4px; display: flex; align-items: center; justify-content: center; font-weight: bold; font-size: 13px; }
    .unk { background: #333; color: #666; }
    .free { background: #e0e0e0; color: #111; }
    .wall { background: #d32f2f; color: #fff; }
    .start-cell { outline: 2px solid #4caf50; }
    .bot { background: #2196F3 !important; color: #fff !important; }

    /* PANEL DE CONFIRMACIÓN PASO A PASO */
    .confirm-panel { width: 95%; max-width: 380px; background: #102a43; border: 2px solid #29b6f6; border-radius: 10px; padding: 12px; margin-bottom: 10px; box-sizing: border-box; display: none; flex-direction: column; gap: 8px; text-align: center; }
    .confirm-panel.show { display: flex; }
    .confirm-title { font-size: 14px; font-weight: bold; color: #4fc3f7; }
    .confirm-sub { font-size: 12px; color: #e1f5fe; }
    .confirm-btns { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
    .c-yes { padding: 11px 8px; font-size: 13px; border-radius: 8px; border: none; background: #2e7d32; color: #fff; font-weight: bold; }
    .c-yes:active { background: #1b5e20; }
    .c-no { padding: 11px 8px; font-size: 13px; border-radius: 8px; border: none; background: #c62828; color: #fff; font-weight: bold; }
    .c-no:active { background: #8e0000; }

    /* PANEL DE PAUSA Y CORRECCIÓN EN MEDIO DEL MAPEO */
    .pause-panel { width: 95%; max-width: 380px; background: #2a1d15; border: 2px solid #ff9800; border-radius: 10px; padding: 10px; margin-bottom: 10px; box-sizing: border-box; display: none; flex-direction: column; gap: 7px; }
    .pause-panel.show { display: flex; }
    .pause-title { font-size: 13px; font-weight: bold; color: #ffb74d; text-align: center; }
    .pause-sub { font-size: 11px; color: #ddd; text-align: center; }
    .pause-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
    .p-btn { padding: 8px 6px; font-size: 12px; border-radius: 7px; border: none; font-weight: bold; color: #fff; }
    .p-undo { background: #e65100; grid-column: span 2; }
    .p-wall { background: #c62828; }
    .p-free { background: #2e7d32; }
    .p-resume { background: #0288d1; grid-column: span 2; font-size: 13px; padding: 10px; }

    .row { display: flex; justify-content: center; }
    .dpad button { width: 62px; height: 62px; margin: 4px; font-size: 20px; border-radius: 12px; border: none; background: #2196F3; color: white; touch-action: manipulation; user-select: none; }
    .dpad button:active { background: #0b7dda; }
    .dpad .stop { background: #f44336; }

    .modes { display: flex; flex-wrap: wrap; justify-content: center; gap: 6px; margin-top: 10px; max-width: 380px; }
    .m-btn { padding: 9px 10px; font-size: 13px; border-radius: 8px; border: 2px solid transparent; background: #424242; color: #fff; }
    .m-active { background: #ff9800; color: #000; font-weight: bold; border-color: #fff; }
    .m-step-active { background: #0288d1; color: #fff; font-weight: bold; border-color: #fff; }
    .pause-btn { padding: 9px 12px; font-size: 13px; border-radius: 8px; border: 2px solid #ff5252; background: #d32f2f; color: #fff; font-weight: bold; }
    .reset-btn { padding: 9px 10px; font-size: 13px; border-radius: 8px; border: none; background: #546e7a; color: #fff; }
    .calib-open-btn { padding: 9px 10px; font-size: 13px; border-radius: 8px; border: 1px solid #9575cd; background: #512da8; color: #fff; font-weight: bold; }
    .motor-rst-btn { padding: 9px 10px; font-size: 13px; border-radius: 8px; border: 1px solid #ff7043; background: #bf360c; color: #fff; font-weight: bold; }

    .toggle-cfg { width: 95%; max-width: 380px; margin-top: 14px; padding: 10px; border-radius: 8px; border: 1px solid #444; background: #2b2b2b; color: #ffb74d; font-weight: bold; font-size: 14px; cursor: pointer; }
    .cfg-container { width: 95%; max-width: 380px; display: none; flex-direction: column; gap: 10px; margin-top: 8px; }
    .cfg-container.open { display: flex; }
    .panel { background: #222; border: 1px solid #333; border-radius: 10px; padding: 10px 12px; box-sizing: border-box; }
    .panel h3 { margin: 0 0 8px 0; font-size: 13px; color: #4fc3f7; border-bottom: 1px solid #333; padding-bottom: 4px; text-transform: uppercase; letter-spacing: 0.5px; }
    .cfg-row { display: flex; align-items: center; justify-content: space-between; margin-bottom: 7px; font-size: 13px; gap: 6px; }
    .cfg-row:last-child { margin-bottom: 0; }
    .cfg-row input, .cfg-row select { width: 66px; padding: 5px; border-radius: 6px; border: 1px solid #555; background: #121212; color: #fff; text-align: center; font-size: 13px; }
    .cfg-row select { width: 95px; }
    .hint { font-size: 11px; color: #999; margin-top: -4px; margin-bottom: 7px; }
    .btn-save { width: 100%; padding: 11px; font-size: 14px; border-radius: 8px; border: none; background: #00897b; color: #fff; font-weight: bold; margin-top: 4px; }
    .btn-test { padding: 5px 10px; font-size: 12px; border-radius: 6px; border: none; background: #7e57c2; color: #fff; font-weight: bold; min-width: 68px; }
    .btn-calib-inline { width: 100%; padding: 9px; font-size: 13px; border-radius: 8px; border: 1px solid #9575cd; background: #311b92; color: #fff; font-weight: bold; margin-bottom: 4px; }

    .modal-bg { position: fixed; top: 0; left: 0; width: 100%; height: 100%; background: rgba(0,0,0,0.88); display: flex; align-items: center; justify-content: center; z-index: 999; padding: 10px; box-sizing: border-box; }
    .modal-card { background: #222; border: 1px solid #4fc3f7; border-radius: 14px; width: 100%; max-width: 380px; padding: 14px; box-sizing: border-box; text-align: center; max-height: 94vh; overflow-y: auto; }
    .modal-card h2 { margin: 0 0 6px 0; font-size: 16px; color: #4fc3f7; }
    .modal-card p { font-size: 12px; color: #ddd; line-height: 1.35; margin: 4px 0 10px; }
    .wiz-bat { padding: 6px; border-radius: 8px; font-size: 12px; font-weight: bold; margin-bottom: 8px; }
    .wiz-box { background: #181818; border: 1px solid #333; border-radius: 10px; padding: 8px; margin-bottom: 8px; }
    .wiz-box-title { font-size: 12px; font-weight: bold; color: #ffb74d; margin-bottom: 6px; text-transform: uppercase; }
    .wiz-actions { display: flex; flex-wrap: wrap; gap: 5px; justify-content: center; margin-bottom: 6px; }
    .wiz-actions:last-child { margin-bottom: 0; }
    .wiz-btn { padding: 7px 9px; font-size: 11px; border-radius: 7px; border: none; background: #37474f; color: #fff; font-weight: bold; }
    .wiz-btn-primary { background: #7e57c2; font-size: 12px; padding: 8px 12px; width: 100%; }
    .wiz-btn-half { background: #5e35b1; font-size: 12px; padding: 8px 10px; flex: 1; }
    .wiz-grid-2 { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; margin-top: 6px; }
    .wiz-col { background: #222; border: 1px solid #333; border-radius: 8px; padding: 6px; }
    .wiz-col-lbl { font-size: 11px; color: #81d4fa; font-weight: bold; margin-bottom: 5px; }
    .wiz-footer { display: flex; justify-content: space-between; gap: 8px; margin-top: 8px; border-top: 1px solid #333; padding-top: 8px; }
    .btn-skip { flex: 1; padding: 9px; border-radius: 8px; border: 1px solid #666; background: transparent; color: #bbb; font-size: 12px; }
    .btn-done { flex: 1; padding: 9px; border-radius: 8px; border: none; background: #00897b; color: #fff; font-weight: bold; font-size: 12px; }
  </style>
</head>
<body>
  <div id="calibModal" class="modal-bg" style="display:none;">
    <div class="modal-card">
      <h2>🛠️ Calibración en Milisegundos (ms)</h2>
      <div id="wizBatBox" class="wiz-bat bat-ok">Verificando batería...</div>
      <p id="wizText">Giros sobre su propio eje y pausa entre pasos para mayor precisión.</p>

      <div class="wiz-box">
        <div class="wiz-box-title">1. Avance Recto (<span id="lblTc">550</span> ms | Pausa: <span id="lblTp">1000</span> ms)</div>
        <div class="wiz-actions">
          <button class="wiz-btn wiz-btn-primary" onclick="testTiempo('C')">▶ Probar Avance 1 Celda</button>
        </div>
        <div class="wiz-actions">
          <button class="wiz-btn" onclick="ajusteRapido('desvDer')">Se fue a Der ↘</button>
          <button class="wiz-btn" onclick="ajusteRapido('desvIzq')">↙ Se fue a Izq</button>
          <button class="wiz-btn" onclick="ajusteRapido('masDist')">+25 ms Dist</button>
          <button class="wiz-btn" onclick="ajusteRapido('menosDist')">-25 ms Dist</button>
        </div>
        <div class="wiz-actions">
          <button class="wiz-btn" style="background:#0277bd;" onclick="ajusteRapido('pausaMas')">⏱️ Pausa +200ms</button>
          <button class="wiz-btn" style="background:#00695c;" onclick="ajusteRapido('pausaMenos')">⏱️ Pausa -200ms</button>
        </div>
      </div>

      <div class="wiz-box">
        <div class="wiz-box-title">2. Giros 90° Sobre su Eje (en ms)</div>
        <div class="wiz-grid-2">
          <div class="wiz-col">
            <div class="wiz-col-lbl">◄ Giro 90° IZQ (<span id="lblT90L">360</span> ms)</div>
            <div class="wiz-actions">
              <button class="wiz-btn wiz-btn-primary" onclick="testTiempo('L')">▶ Test ◄</button>
            </div>
            <div class="wiz-actions">
              <button class="wiz-btn" onclick="ajusteRapido('g90LMas')">+15 ms</button>
              <button class="wiz-btn" onclick="ajusteRapido('g90LMenos')">-15 ms</button>
            </div>
          </div>

          <div class="wiz-col">
            <div class="wiz-col-lbl">► Giro 90° DER (<span id="lblT90R">360</span> ms)</div>
            <div class="wiz-actions">
              <button class="wiz-btn wiz-btn-primary" onclick="testTiempo('R')">▶ Test ►</button>
            </div>
            <div class="wiz-actions">
              <button class="wiz-btn" onclick="ajusteRapido('g90RMas')">+15 ms</button>
              <button class="wiz-btn" onclick="ajusteRapido('g90RMenos')">-15 ms</button>
            </div>
          </div>
        </div>
      </div>

      <div class="wiz-box">
        <div class="wiz-box-title">3. Giro 180° Sobre su Eje (<span id="lblT180">700</span> ms)</div>
        <div class="wiz-actions">
          <button class="wiz-btn wiz-btn-half" onclick="testTiempo('8')">▶ Test 180° ↻</button>
          <button class="wiz-btn" onclick="ajusteRapido('g180Mas')">+30 ms</button>
          <button class="wiz-btn" onclick="ajusteRapido('g180Menos')">-30 ms</button>
        </div>
      </div>

      <div class="wiz-footer">
        <button class="btn-skip" onclick="cerrarAsistente(false)">Cerrar / Saltar</button>
        <button class="btn-done" onclick="cerrarAsistente(true)">💾 Guardar Permanente</button>
      </div>
    </div>
  </div>

  <div class="status-bar">
    <span id="batBadge" class="badge bat-ok">🔋 Batería OK</span>
    <span id="wifiBadge" class="wifi-good">📶 Wi-Fi: --</span>
  </div>

  <div id="alertBox" class="alert-box alert-ok">Camino despejado</div>

  <div class="sensors">
    <div class="sensor-box">IZQ<span id="dL" class="val">--</span></div>
    <div class="sensor-box">CENTRO<span id="dC" class="val">--</span></div>
    <div class="sensor-box">DER<span id="dR" class="val">--</span></div>
  </div>

  <div class="grid-wrap">
    <div id="grid" class="grid"></div>
  </div>

  <!-- CUADRO DE CONFIRMACIÓN DEL MODO PASO A PASO -->
  <div id="confirmPanel" class="confirm-panel">
    <div class="confirm-title">❓ ¿El avance a (<span id="confPos">0,0</span>) está bien?</div>
    <div class="confirm-sub">Confirma si quedó centrado en la casilla o si hubo algún error.</div>
    <div class="confirm-btns">
      <button class="c-yes" onclick="confirmarPaso(1)">✅ Sí, continuar</button>
      <button class="c-no" onclick="confirmarPaso(-1)">❌ Mal (Deshacer)</button>
    </div>
  </div>

  <!-- PANEL DE PAUSA Y CORRECCIÓN DEL MAPEO -->
  <div id="pausePanel" class="pause-panel">
    <div class="pause-title">⏸ MAPEO PAUSADO — Corrección Rápida</div>
    <div class="pause-sub">Acomoda el carro físicamente o corrige el mapa antes de continuar:</div>
    <div class="pause-grid">
      <button class="p-btn p-undo" onclick="deshacerPaso()">↩ Deshacer Último Paso (Historial: <span id="histCount">0</span>)</button>
      <button class="p-btn p-wall" onclick="marcarFrente(1)">🧱 Frente = Pared</button>
      <button class="p-btn p-free" onclick="marcarFrente(0)">⬜ Frente = Libre</button>
      <button class="p-btn p-resume" onclick="reanudarMapeo()">▶ Reanudar Mapeo</button>
    </div>
  </div>

  <div class="dpad">
    <div class="row">
      <button onmousedown="cmd('F')" onmouseup="cmd('S')" ontouchstart="cmd('F')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">▲</button>
    </div>
    <div class="row">
      <button onmousedown="cmd('L')" onmouseup="cmd('S')" ontouchstart="cmd('L')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">◄</button>
      <button class="stop" onclick="pausarOParar()">■</button>
      <button onmousedown="cmd('R')" onmouseup="cmd('S')" ontouchstart="cmd('R')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">►</button>
    </div>
    <div class="row">
      <button onmousedown="cmd('B')" onmouseup="cmd('S')" ontouchstart="cmd('B')" ontouchend="cmd('S')" ontouchcancel="cmd('S')">▼</button>
    </div>
  </div>

  <div class="modes">
    <button id="btn0" class="m-btn m-active" onclick="setMode(0, false)">Manual</button>
    <button id="btn1" class="m-btn" onclick="setMode(1, false)">Mapear A*</button>
    <button id="btnStep" class="m-btn" onclick="setMode(1, true)">👣 Paso a Paso</button>
    <button id="btnPause" class="pause-btn" onclick="pausarMapeo()" style="display:none;">⏸ Pausar</button>
    <button class="calib-open-btn" onclick="abrirCalibracion()">🛠️ Calibrar</button>
    <button class="reset-btn" onclick="resetMap()">Borrar Mapa</button>
    <button class="motor-rst-btn" onclick="resetMotors()">⚡ Reiniciar Motores</button>
  </div>

  <button class="toggle-cfg" onclick="toggleConfig()">⚙️ Configuración Avanzada ▼</button>

  <div id="cfgPanel" class="cfg-container">
    <button class="btn-calib-inline" onclick="abrirCalibracion()">🛠️ Abrir Asistente de Calibración en ms</button>

    <div class="panel">
      <h3>1. Potencia y Arranque de Motores</h3>
      <div class="cfg-row">
        <span>Motor Izquierdo (PWM):</span>
        <input type="number" id="inPwmIzq" min="60" max="255" value="230">
      </div>
      <div class="cfg-row">
        <span>Motor Derecho (PWM):</span>
        <input type="number" id="inPwmDer" min="60" max="255" value="230">
      </div>
      <div class="cfg-row">
        <span>Desfase Arranque (ms):</span>
        <input type="number" id="inDesfase" min="-150" max="150" step="5" value="0">
      </div>
      <div class="hint">0 = juntos | (+) Izq primero | (-) Der primero</div>
      <div class="cfg-row">
        <span>Corrección Emergencia Lateral (%):</span>
        <input type="number" id="inFactor" min="50" max="98" value="85">
      </div>
      <div class="hint">Solo actúa si un lado está a menos de 9 cm de una pared</div>
    </div>

    <div class="panel">
      <h3>2. Tiempos, Pausa y Giros Sobre su Eje (ms)</h3>
      <div class="cfg-row">
        <span>Pausa / Pensar entre pasos (ms):</span>
        <input type="number" id="tPausa" min="100" max="5000" step="100" value="1000">
      </div>
      <div class="hint">1000 ms = 1 seg de descanso para frenar y leer sensores sin inercia</div>
      <div class="cfg-row">
        <span>Avance 1 Celda (ms):</span>
        <input type="number" id="tCelda" step="5" value="550">
        <button class="btn-test" onclick="testTiempo('C')">▶ Test</button>
      </div>
      <div class="cfg-row">
        <span>Giro 90° Izq (ms):</span>
        <input type="number" id="t90L" step="5" value="360">
        <button class="btn-test" onclick="testTiempo('L')">▶ Test ◄</button>
      </div>
      <div class="cfg-row">
        <span>Giro 90° Der (ms):</span>
        <input type="number" id="t90R" step="5" value="360">
        <button class="btn-test" onclick="testTiempo('R')">▶ Test ►</button>
      </div>
      <div class="cfg-row">
        <span>Giro 180° (ms):</span>
        <input type="number" id="t180" step="10" value="700">
        <button class="btn-test" onclick="testTiempo('8')">▶ Test 180</button>
      </div>
    </div>

    <div class="panel">
      <h3>3. Distancias de Sensores (cm)</h3>
      <div class="cfg-row">
        <span>Freno Frontal (Manual):</span>
        <input type="number" id="inDistC" step="1" value="22">
      </div>
      <div class="cfg-row">
        <span>Parada Emergencia (Avance):</span>
        <input type="number" id="inEmerg" step="1" value="16">
      </div>
      <div class="cfg-row">
        <span>Sensor Izquierdo (Izq):</span>
        <input type="number" id="inDistL" step="1" value="17">
      </div>
      <div class="cfg-row">
        <span>Sensor Derecho (Der):</span>
        <input type="number" id="inDistR" step="1" value="16">
      </div>
      <div class="cfg-row">
        <span>Detección Pared Celda (A*):</span>
        <input type="number" id="inUmbCel" step="1" value="28">
      </div>
    </div>

    <div class="panel">
      <h3>4. Mapa y Punto de Inicio</h3>
      <div class="cfg-row">
        <span>Tamaño (Filas × Cols):</span>
        <div>
          <input type="number" id="inFilas" min="3" max="15" value="6" style="width:48px"> ×
          <input type="number" id="inCols" min="3" max="15" value="6" style="width:48px">
        </div>
      </div>
      <div class="cfg-row">
        <span>Celda Inicio (Fila, Col):</span>
        <div>
          <input type="number" id="inStartF" min="0" max="14" value="0" style="width:48px"> ,
          <input type="number" id="inStartC" min="0" max="14" value="0" style="width:48px">
        </div>
      </div>
      <div class="cfg-row">
        <span>Orientación Inicial:</span>
        <select id="inStartD">
          <option value="0">▲ Norte</option>
          <option value="1" selected>► Este</option>
          <option value="2">▼ Sur</option>
          <option value="3">◄ Oeste</option>
        </select>
      </div>
    </div>

    <button class="btn-save" onclick="guardarTodo()">💾 Guardar en Memoria Permanente</button>
  </div>

  <script>
    const arrows = ['▲', '►', '▼', '◄'];
    let lastAlert = '';
    let configCargada = false;
    let asistenteMostrado = false;
    let currentMode = 0;
    let isStepMode = false;

    function toggleConfig() {
      document.getElementById('cfgPanel').classList.toggle('open');
    }

    function actualizarEtiquetasModal() {
      document.getElementById('lblTc').innerText   = document.getElementById('tCelda').value;
      document.getElementById('lblTp').innerText   = document.getElementById('tPausa').value;
      document.getElementById('lblT90L').innerText = document.getElementById('t90L').value;
      document.getElementById('lblT90R').innerText = document.getElementById('t90R').value;
      document.getElementById('lblT180').innerText = document.getElementById('t180').value;
    }

    function abrirCalibracion() {
      cmd('S');
      actualizarEtiquetasModal();
      document.getElementById('wizText').innerText = 'Giros sobre su propio eje y pausa entre pasos para mayor precisión.';
      document.getElementById('calibModal').style.display = 'flex';
    }

    function cmd(c) { fetch('/' + c).catch(() => {}); }
    function setMode(m, step) {
      fetch('/setmode?m=' + m + '&step=' + (step ? '1' : '0')).catch(() => {});
    }
    function reanudarMapeo() {
      fetch('/setmode?m=1&step=' + (isStepMode ? '1' : '0')).catch(() => {});
    }
    function confirmarPaso(ok) {
      fetch('/confirm?ok=' + ok).catch(() => {});
    }
    function pausarMapeo() { fetch('/pause').catch(() => {}); }
    function pausarOParar() {
      if (currentMode === 1) pausarMapeo();
      else cmd('S');
    }
    function deshacerPaso() { fetch('/undo').catch(() => {}); }
    function marcarFrente(val) { fetch('/markfront?v=' + val).catch(() => {}); }
    function resetMap() { fetch('/reset').catch(() => {}); }
    function resetMotors() { fetch('/resetmotors').catch(() => {}); }

    function ajusteRapido(accion) {
      let pwmL = parseInt(document.getElementById('inPwmIzq').value);
      let pwmR = parseInt(document.getElementById('inPwmDer').value);
      let tc   = parseInt(document.getElementById('tCelda').value);
      let tp   = parseInt(document.getElementById('tPausa').value);
      let t90l = parseInt(document.getElementById('t90L').value);
      let t90r = parseInt(document.getElementById('t90R').value);
      let t180 = parseInt(document.getElementById('t180').value);

      if (accion === 'desvDer') {
        if (pwmR < 250) pwmR = Math.min(255, pwmR + 6);
        else pwmL = Math.max(120, pwmL - 6);
        document.getElementById('wizText').innerText = 'PWM Izq=' + pwmL + ', PWM Der=' + pwmR + '. Prueba avance de nuevo.';
      } else if (accion === 'desvIzq') {
        if (pwmL < 250) pwmL = Math.min(255, pwmL + 6);
        else pwmR = Math.max(120, pwmR - 6);
        document.getElementById('wizText').innerText = 'PWM Izq=' + pwmL + ', PWM Der=' + pwmR + '. Prueba avance de nuevo.';
      } else if (accion === 'masDist') {
        tc += 25;
        document.getElementById('wizText').innerText = 'Avance 1 celda: ' + tc + ' ms.';
      } else if (accion === 'menosDist') {
        tc = Math.max(100, tc - 25);
        document.getElementById('wizText').innerText = 'Avance 1 celda: ' + tc + ' ms.';
      } else if (accion === 'pausaMas') {
        tp = Math.min(5000, tp + 200);
        document.getElementById('wizText').innerText = 'Pausa entre pasos: ' + tp + ' ms.';
      } else if (accion === 'pausaMenos') {
        tp = Math.max(100, tp - 200);
        document.getElementById('wizText').innerText = 'Pausa entre pasos: ' + tp + ' ms.';
      } else if (accion === 'g90LMas') {
        t90l += 15;
        document.getElementById('wizText').innerText = 'Giro 90° Izquierda: ' + t90l + ' ms.';
      } else if (accion === 'g90LMenos') {
        t90l = Math.max(80, t90l - 15);
        document.getElementById('wizText').innerText = 'Giro 90° Izquierda: ' + t90l + ' ms.';
      } else if (accion === 'g90RMas') {
        t90r += 15;
        document.getElementById('wizText').innerText = 'Giro 90° Derecha: ' + t90r + ' ms.';
      } else if (accion === 'g90RMenos') {
        t90r = Math.max(80, t90r - 15);
        document.getElementById('wizText').innerText = 'Giro 90° Derecha: ' + t90r + ' ms.';
      } else if (accion === 'g180Mas') {
        t180 += 30;
        document.getElementById('wizText').innerText = 'Giro 180°: ' + t180 + ' ms.';
      } else if (accion === 'g180Menos') {
        t180 = Math.max(150, t180 - 30);
        document.getElementById('wizText').innerText = 'Giro 180°: ' + t180 + ' ms.';
      }

      document.getElementById('inPwmIzq').value = pwmL;
      document.getElementById('inPwmDer').value = pwmR;
      document.getElementById('tCelda').value = tc;
      document.getElementById('tPausa').value = tp;
      document.getElementById('t90L').value = t90l;
      document.getElementById('t90R').value = t90r;
      document.getElementById('t180').value = t180;
      actualizarEtiquetasModal();
      guardarTodo(false);
    }

    function cerrarAsistente(guardar) {
      document.getElementById('calibModal').style.display = 'none';
      if (guardar) guardarTodo(true);
      else fetch('/skipcalib').catch(() => {});
    }

    function guardarTodo(permanente = true) {
      const params = new URLSearchParams({
        perm: permanente ? '1' : '0',
        f: document.getElementById('inFilas').value,
        c: document.getElementById('inCols').value,
        sf: document.getElementById('inStartF').value,
        sc: document.getElementById('inStartC').value,
        sd: document.getElementById('inStartD').value,
        tp: document.getElementById('tPausa').value,
        tc: document.getElementById('tCelda').value,
        t90l: document.getElementById('t90L').value,
        t90r: document.getElementById('t90R').value,
        t180: document.getElementById('t180').value,
        pwml: document.getElementById('inPwmIzq').value,
        pwmr: document.getElementById('inPwmDer').value,
        desf: document.getElementById('inDesfase').value,
        fac: document.getElementById('inFactor').value,
        dc: document.getElementById('inDistC').value,
        em: document.getElementById('inEmerg').value,
        dl: document.getElementById('inDistL').value,
        dr: document.getElementById('inDistR').value,
        uc: document.getElementById('inUmbCel').value
      });
      fetch('/saveconfig?' + params.toString()).catch(() => {});
    }

    function testTiempo(tipo) {
      guardarTodo(false);
      setTimeout(() => { fetch('/test?t=' + tipo).catch(() => {}); }, 100);
    }

    window.addEventListener('blur', () => { if (currentMode === 0) cmd('S'); });
    document.addEventListener('visibilitychange', () => { if (document.hidden && currentMode === 0) cmd('S'); });

    setInterval(() => {
      fetch('/state').then(r => r.json()).then(d => {
        currentMode = d.mode;
        isStepMode = d.stepMode;
        document.getElementById('dL').innerText = (d.L >= 900 ? '---' : d.L + ' cm');
        document.getElementById('dC').innerText = (d.C >= 900 ? '---' : d.C + ' cm');
        document.getElementById('dR').innerText = (d.R >= 900 ? '---' : d.R + ' cm');
        document.getElementById('histCount').innerText = d.hist;
        document.getElementById('confPos').innerText = d.rf + ',' + d.rc;

        const bb = document.getElementById('batBadge');
        const wb = document.getElementById('wizBatBox');
        if (d.batWarn) {
          bb.className = 'badge bat-warn';
          bb.innerText = '⚠️ ' + d.batTxt;
          wb.className = 'wiz-bat bat-warn';
          wb.innerText = '⚠️ ' + d.batTxt;
        } else {
          bb.className = 'badge bat-ok';
          bb.innerText = '🔋 ' + d.batTxt;
          wb.className = 'wiz-bat bat-ok';
          wb.innerText = '🔋 ' + d.batTxt;
        }

        const wf = document.getElementById('wifiBadge');
        if (d.rssi >= -60) {
          wf.className = 'wifi-good';
          wf.innerText = '📶 Excelente (' + d.rssi + ' dBm)';
        } else if (d.rssi >= -75) {
          wf.className = 'wifi-mid';
          wf.innerText = '📶 Buena (' + d.rssi + ' dBm)';
        } else {
          wf.className = 'wifi-bad';
          wf.innerText = '📶 Débil (' + d.rssi + ' dBm)';
        }

        if (!configCargada) {
          document.getElementById('inFilas').value = d.filas;
          document.getElementById('inCols').value = d.cols;
          document.getElementById('inStartF').value = d.sf;
          document.getElementById('inStartC').value = d.sc;
          document.getElementById('inStartD').value = d.sd;
          document.getElementById('tPausa').value = d.tp;
          document.getElementById('tCelda').value = d.tc;
          document.getElementById('t90L').value = d.t90l;
          document.getElementById('t90R').value = d.t90r;
          document.getElementById('t180').value = d.t180;
          document.getElementById('inPwmIzq').value = d.pwml;
          document.getElementById('inPwmDer').value = d.pwmr;
          document.getElementById('inDesfase').value = d.desf;
          document.getElementById('inFactor').value = d.fac;
          document.getElementById('inDistC').value = d.dc;
          document.getElementById('inEmerg').value = d.em;
          document.getElementById('inDistL').value = d.dl;
          document.getElementById('inDistR').value = d.dr;
          document.getElementById('inUmbCel').value = d.uc;
          actualizarEtiquetasModal();
          configCargada = true;
        }

        if (d.needCalib && !asistenteMostrado) {
          document.getElementById('calibModal').style.display = 'flex';
          asistenteMostrado = true;
        }

        const ab = document.getElementById('alertBox');
        if (d.aviso && d.aviso.length > 0) {
          ab.className = 'alert-box alert-warn';
          ab.innerText = '⚠️ ' + d.aviso;
          if (d.aviso !== lastAlert && navigator.vibrate) navigator.vibrate(150);
        } else {
          ab.className = 'alert-box alert-ok';
          let stTxt = 'Manual listo';
          if (d.mode === 1) stTxt = d.stepMode ? 'Paso a Paso activo...' : 'Mapeando y retornando al inicio...';
          else if (d.mode === 2) stTxt = 'Mapeo en PAUSA';
          ab.innerText = 'Estado: ' + stTxt;
        }
        lastAlert = d.aviso;

        document.getElementById('btn0').className = 'm-btn' + (d.mode === 0 ? ' m-active' : '');
        document.getElementById('btn1').className = 'm-btn' + (d.mode === 1 && !d.stepMode ? ' m-active' : '');
        document.getElementById('btnStep').className = 'm-btn' + (d.mode === 1 && d.stepMode ? ' m-step-active' : '');
        document.getElementById('btnPause').style.display = (d.mode === 1) ? 'inline-block' : 'none';
        document.getElementById('confirmPanel').className = 'confirm-panel' + (d.waitConfirm ? ' show' : '');
        document.getElementById('pausePanel').className = 'pause-panel' + (d.mode === 2 && !d.waitConfirm ? ' show' : '');

        const g = document.getElementById('grid');
        g.style.gridTemplateColumns = 'repeat(' + d.cols + ', 28px)';
        g.innerHTML = '';
        for (let f = 0; f < d.filas; f++) {
          for (let c = 0; c < d.cols; c++) {
            const div = document.createElement('div');
            const v = d.map[f][c];
            div.className = 'cell ' + (v === -1 ? 'unk' : (v === 0 ? 'free' : 'wall'));
            if (f === d.sf && c === d.sc) div.className += ' start-cell';
            if (f === d.rf && c === d.rc) {
              div.className += ' bot';
              div.innerText = arrows[d.rd];
            } else if (v === 1) {
              div.innerText = '█';
            } else if (f === d.sf && c === d.sc) {
              div.innerText = '⌂';
            }
            g.appendChild(div);
          }
        }
      }).catch(() => {
        const wf = document.getElementById('wifiBadge');
        wf.className = 'wifi-bad';
        wf.innerText = '📶 Sin conexión';
      });
    }, 300);
  </script>
</body>
</html>
)HTML";

// ============================================================
// 7. SENSORES, DIAGNÓSTICO DE ENERGÍA Y CONTROL DE MOTORES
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

float medianaDeTres(float a, float b, float c) {
  if ((a <= b && b <= c) || (c <= b && b <= a)) return b;
  if ((b <= a && a <= c) || (c <= a && a <= b)) return a;
  return c;
}

void updateSensors() {
  if (millis() - lastPingTime >= 25) {
    lastPingTime = millis();
    if (sensorTurn == 0) {
      histL[idxHist] = readUltrasonic(trigL, echoL);
      distL = medianaDeTres(histL[0], histL[1], histL[2]);
    } else if (sensorTurn == 1) {
      histC[idxHist] = readUltrasonic(trigC, echoC);
      distC = medianaDeTres(histC[0], histC[1], histC[2]);
    } else if (sensorTurn == 2) {
      histR[idxHist] = readUltrasonic(trigR, echoR);
      distR = medianaDeTres(histR[0], histR[1], histR[2]);
      idxHist = (idxHist + 1) % 3;
    }
    sensorTurn = (sensorTurn + 1) % 3;
  }
}

void actualizarDiagnosticoSistema() {
  static unsigned long lastDiag = 0;
  if (millis() - lastDiag < 1000) return;
  lastDiag = millis();

  wifi_sta_list_t wifi_sta_list;
  memset(&wifi_sta_list, 0, sizeof(wifi_sta_list));
  if (esp_wifi_ap_get_sta_list(&wifi_sta_list) == ESP_OK && wifi_sta_list.num > 0) {
    wifiRssi = wifi_sta_list.sta[0].rssi;
  }

  if (distL >= 990.0f && distC >= 990.0f && distR >= 990.0f && currentMotion != 'S') {
    alertaBateria = true;
    estadoBateriaTexto = "Caída de voltaje detectada";
  }
}

float leerMedianaSensor(int trig, int echo) {
  float lecturas[3];
  for (int i = 0; i < 3; i++) {
    lecturas[i] = readUltrasonic(trig, echo);
    delay(15);
    server.handleClient();
  }
  std::sort(lecturas, lecturas + 3);
  return lecturas[1];
}

bool peligroFrontalOEsquina() {
  if (distC < distSensorFrontalCm) return true;
  if (distC < (distSensorFrontalCm + 5.0f) && (distL < distSensorIzqCm || distR < distSensorDerCm)) {
    return true;
  }
  return false;
}

void setMotorLeft(int dir, int speed = -1) {
  if (speed < 0) speed = pwmCruceroIzq;
  if (dir > 0) {
    ledcWrite(IN2, 0);
    if (motorLeftDir <= 0) {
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

void setMotorRight(int dir, int speed = -1) {
  if (speed < 0) speed = pwmCruceroDer;
  if (dir > 0) {
    ledcWrite(IN4, 0);
    if (motorRightDir <= 0) {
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

void reiniciarSistemaMotores() {
  modoActual = MODO_MANUAL;
  esperandoConfirmacion = false;
  command = 'S';
  currentMotion = 'S';
  motorLeftDir = 0;
  motorRightDir = 0;
  misionPendiente = false;
  testPendiente = 'N';

  ledcDetach(IN1);
  ledcDetach(IN2);
  ledcDetach(IN3);
  ledcDetach(IN4);

  pinMode(IN1, OUTPUT); digitalWrite(IN1, LOW);
  pinMode(IN2, OUTPUT); digitalWrite(IN2, LOW);
  pinMode(IN3, OUTPUT); digitalWrite(IN3, LOW);
  pinMode(IN4, OUTPUT); digitalWrite(IN4, LOW);
  delay(150);

  ledcAttach(IN1, FREQ_PWM, RES_PWM);
  ledcAttach(IN2, FREQ_PWM, RES_PWM);
  ledcAttach(IN3, FREQ_PWM, RES_PWM);
  ledcAttach(IN4, FREQ_PWM, RES_PWM);

  ledcWrite(IN1, 0);
  ledcWrite(IN2, 0);
  ledcWrite(IN3, 0);
  ledcWrite(IN4, 0);

  alertaBateria = false;
  estadoBateriaTexto = "Batería OK (Reiniciado)";
  avisoTexto = "Motores reiniciados y listos";
}

void arrancarRectoSincronizado(int dir) {
  int pinIzq = (dir > 0) ? IN1 : IN2;
  int pinDer = (dir > 0) ? IN3 : IN4;

  ledcWrite(IN1, 0); ledcWrite(IN2, 0);
  ledcWrite(IN3, 0); ledcWrite(IN4, 0);

  if (desfaseRectoMs == 0) {
    ledcWrite(pinIzq, PWM_KICKSTART);
    ledcWrite(pinDer, PWM_KICKSTART);
    delay(TIEMPO_KICK_MS);
    ledcWrite(pinIzq, pwmCruceroIzq);
    ledcWrite(pinDer, pwmCruceroDer);
  } else if (desfaseRectoMs > 0) {
    ledcWrite(pinIzq, PWM_KICKSTART);
    delay(desfaseRectoMs);
    ledcWrite(pinDer, PWM_KICKSTART);
    delay(TIEMPO_KICK_MS);
    ledcWrite(pinIzq, pwmCruceroIzq);
    ledcWrite(pinDer, pwmCruceroDer);
  } else {
    ledcWrite(pinDer, PWM_KICKSTART);
    delay(-desfaseRectoMs);
    ledcWrite(pinIzq, PWM_KICKSTART);
    delay(TIEMPO_KICK_MS);
    ledcWrite(pinIzq, pwmCruceroIzq);
    ledcWrite(pinDer, pwmCruceroDer);
  }

  motorLeftDir = dir;
  motorRightDir = dir;
}

void arrancarGiroSobreEje(char dirGiro) {
  ledcWrite(IN1, 0); ledcWrite(IN2, 0);
  ledcWrite(IN3, 0); ledcWrite(IN4, 0);

  if (dirGiro == 'L') {
    ledcWrite(IN2, PWM_KICKSTART);
    ledcWrite(IN3, PWM_KICKSTART);
    delay(TIEMPO_KICK_MS);
    ledcWrite(IN2, pwmCruceroIzq);
    ledcWrite(IN3, pwmCruceroDer);
    motorLeftDir = -1;
    motorRightDir = 1;
  } else {
    ledcWrite(IN1, PWM_KICKSTART);
    ledcWrite(IN4, PWM_KICKSTART);
    delay(TIEMPO_KICK_MS);
    ledcWrite(IN1, pwmCruceroIzq);
    ledcWrite(IN4, pwmCruceroDer);
    motorLeftDir = 1;
    motorRightDir = -1;
  }
}

void executeMotion(char target) {
  if (target == currentMotion) return;
  if (currentMotion != 'S' && target != 'S') {
    stopMotorsNow();
    delay(50);
  }
  switch (target) {
    case 'F': arrancarRectoSincronizado(1);  break;
    case 'B': arrancarRectoSincronizado(-1); break;
    case 'L': arrancarGiroSobreEje('L');     break;
    case 'R': arrancarGiroSobreEje('R');     break;
    default:  stopMotorsNow(); break;
  }
  currentMotion = target;
}

bool esperarEnModo(unsigned long ms, int modoEsperado) {
  if (ms == 0) return true;
  unsigned long t0 = millis();
  while (millis() - t0 < ms) {
    server.handleClient();
    updateSensors();
    if (modoActual != modoEsperado) {
      stopMotorsNow();
      return false;
    }
    delay(2);
  }
  return true;
}

// ============================================================
// BLOQUES DE MOVIMIENTO CALIBRADO CON PAUSA CONFIGURABLE
// ============================================================
int avanzarUnaCeldaCalibrada(int modoEsperado, bool frenarAlFinal) {
  executeMotion('F');

  unsigned long t0 = millis();
  while (millis() - t0 < tiempoCeldaMs) {
    server.handleClient();
    updateSensors();

    if (modoActual != modoEsperado) {
      stopMotorsNow();
      return 0;
    }

    bool choqueEsquina = (distC < (distParadaEmergenciaCm + 5.0f)) &&
                         (distL < ZONA_SEGURIDAD_LATERAL_CM || distR < ZONA_SEGURIDAD_LATERAL_CM);
    if (distC < distParadaEmergenciaCm || choqueEsquina) {
      stopMotorsNow();
      avisoTexto = "Obstáculo/esquina detectado (" + String(distC, 0) + " cm)";
      if (millis() - t0 < (tiempoCeldaMs * 65) / 100) return -1;
      return 1;
    }

    if (distL < ZONA_SEGURIDAD_LATERAL_CM && distL < distR) {
      setMotorLeft(1, pwmCruceroIzq);
      setMotorRight(1, pwmCorregidoDer());
    } else if (distR < ZONA_SEGURIDAD_LATERAL_CM && distR < distL) {
      setMotorLeft(1, pwmCorregidoIzq());
      setMotorRight(1, pwmCruceroDer);
    } else {
      setMotorLeft(1, pwmCruceroIzq);
      setMotorRight(1, pwmCruceroDer);
    }
    delay(5);
  }

  if (frenarAlFinal) {
    stopMotorsNow();
    // Pausa configurable (por defecto 1000 ms) para frenar inercia y estabilizar sensores
    if (!esperarEnModo(tiempoPausaPasoMs, modoEsperado)) return 0;
  }
  return 1;
}

bool ejecutarGiroCalibrado(char dirGiro, unsigned long duracionMs, int modoEsperado) {
  executeMotion(dirGiro);
  if (!esperarEnModo(duracionMs, modoEsperado)) return false;
  stopMotorsNow();
  // Pausa configurable (por defecto 1000 ms) después del giro antes de leer o avanzar
  return esperarEnModo(tiempoPausaPasoMs, modoEsperado);
}

void ejecutarPruebaCalibracion(char tipo) {
  if (tipo == 'C') {
    avisoTexto = "Probando 1 Celda (" + String(tiempoCeldaMs) + " ms)...";
    avanzarUnaCeldaCalibrada(MODO_MANUAL, true);
  } 
  else if (tipo == 'L') {
    avisoTexto = "Probando Giro 90° IZQ (" + String(tiempoGiro90IzqMs) + " ms)...";
    ejecutarGiroCalibrado('L', tiempoGiro90IzqMs, MODO_MANUAL);
  } 
  else if (tipo == 'R') {
    avisoTexto = "Probando Giro 90° DER (" + String(tiempoGiro90DerMs) + " ms)...";
    ejecutarGiroCalibrado('R', tiempoGiro90DerMs, MODO_MANUAL);
  } 
  else if (tipo == '8') {
    avisoTexto = "Probando Giro 180° (" + String(tiempoGiro180Ms) + " ms)...";
    ejecutarGiroCalibrado('R', tiempoGiro180Ms, MODO_MANUAL);
  }
  avisoTexto = "";
}

// ============================================================
// 8. MODO 1: ESCANEO, MAPEO A*, PASO A PASO Y RETORNO AL INICIO
// ============================================================
bool enRango(int f, int c) { return f >= 0 && f < filasActuales && c >= 0 && c < colsActuales; }

void registrarPasoEnHistorial(Estado prev, int modF, int modC) {
  if (historialPasos.size() >= 60) historialPasos.erase(historialPasos.begin());
  historialPasos.push_back({prev, modF, modC});
}

void deshacerUltimoPasoInterno() {
  stopMotorsNow();
  if (!historialPasos.empty()) {
    RegistroPaso ult = historialPasos.back();
    historialPasos.pop_back();
    if (enRango(ult.celdaModificadaF, ult.celdaModificadaC)) {
      laberinto[ult.celdaModificadaF][ult.celdaModificadaC] = CELDA_DESCONOCIDA;
    }
    posActual = ult.posAnterior;
    avisoTexto = "Paso deshecho -> Posición (" + String(posActual.f) + "," + String(posActual.c) + ")";
  } else {
    avisoTexto = "No hay pasos anteriores para deshacer";
  }
}

// Espera la respuesta del usuario en el modo Paso a Paso
bool pedirConfirmacionDeAvance() {
  if (!modoPasoAPaso) return true;

  stopMotorsNow();
  esperandoConfirmacion = true;
  respuestaConfirmacion = 0;
  avisoTexto = "Esperando confirmación: ¿Avance a (" + String(posActual.f) + "," + String(posActual.c) + ") bien?";

  while (modoActual == MODO_MAPEO && esperandoConfirmacion && respuestaConfirmacion == 0) {
    server.handleClient();
    updateSensors();
    delay(10);
  }

  esperandoConfirmacion = false;

  if (respuestaConfirmacion == 1) {
    respuestaConfirmacion = 0;
    avisoTexto = "";
    return true;
  }

  if (respuestaConfirmacion == -1) {
    respuestaConfirmacion = 0;
    deshacerUltimoPasoInterno();
    modoActual = MODO_PAUSA;
    avisoTexto = "Avance cancelado y deshecho. Acomoda el carro y pulsa Reanudar.";
    return false;
  }

  return false;
}

void actualizarCeldaConSensor(int f, int c, int dirSensor, float distancia) {
  int nf = f + df[dirSensor];
  int nc = c + dc[dirSensor];
  if (!enRango(nf, nc)) return;

  if (laberinto[nf][nc] == CELDA_DESCONOCIDA) {
    laberinto[nf][nc] = (distancia < umbralObstaculoCeldaCm) ? CELDA_PARED : CELDA_LIBRE;
  }
}

void escanearAlrededor(Estado pos) {
  laberinto[pos.f][pos.c] = CELDA_LIBRE;

  distC = leerMedianaSensor(trigC, echoC);
  distL = leerMedianaSensor(trigL, echoL);
  distR = leerMedianaSensor(trigR, echoR);

  actualizarCeldaConSensor(pos.f, pos.c, pos.dir, distC);
  actualizarCeldaConSensor(pos.f, pos.c, (pos.dir + 3) % 4, distL);
  actualizarCeldaConSensor(pos.f, pos.c, (pos.dir + 1) % 4, distR);
}

bool esFronteraDeExploracion(int f, int c) {
  if (laberinto[f][c] != CELDA_LIBRE) return false;
  for (int d = 0; d < 4; d++) {
    int nf = f + df[d];
    int nc = c + dc[d];
    if (enRango(nf, nc) && laberinto[nf][nc] == CELDA_DESCONOCIDA) return true;
  }
  return false;
}

int costoDeGiro(int dActual, int dNueva) {
  int diff = (dNueva - dActual + 4) % 4;
  if (diff == 0) return 0;
  if (diff == 1) return tiempoGiro90DerMs / 10;
  if (diff == 3) return tiempoGiro90IzqMs / 10;
  return costoGiro180();
}

std::vector<Comando> reconstruirComandos(Estado padre[MAX_DIM][MAX_DIM][4], Estado objetivo) {
  std::vector<Comando> comandos;
  if (objetivo.f == -1) return comandos;

  std::vector<Estado> ruta;
  Estado cur = objetivo;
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

std::vector<Comando> planificarAEstrella(Estado inicio, bool buscarInicio, int destF = 0, int destC = 0) {
  static int gCost[MAX_DIM][MAX_DIM][4];
  static Estado padre[MAX_DIM][MAX_DIM][4];

  for (int f = 0; f < filasActuales; f++)
    for (int c = 0; c < colsActuales; c++)
      for (int d = 0; d < 4; d++) {
        gCost[f][c][d] = INT_MAX;
        padre[f][c][d] = {-1, -1, -1};
      }

  std::priority_queue<Nodo, std::vector<Nodo>, std::greater<Nodo>> abiertos;
  int h0 = buscarInicio ? (abs(inicio.f - destF) + abs(inicio.c - destC)) * costoAvanzar() : 0;
  gCost[inicio.f][inicio.c][inicio.dir] = 0;
  abiertos.push({inicio.f, inicio.c, inicio.dir, 0, h0});

  Estado objetivoAlcanzado = {-1, -1, -1};

  while (!abiertos.empty()) {
    Nodo act = abiertos.top();
    abiertos.pop();
    if (act.g > gCost[act.f][act.c][act.dir]) continue;

    if (buscarInicio) {
      if (act.f == destF && act.c == destC) {
        objetivoAlcanzado = {act.f, act.c, act.dir};
        break;
      }
    } else {
      if (!(act.f == inicio.f && act.c == inicio.c) && esFronteraDeExploracion(act.f, act.c)) {
        objetivoAlcanzado = {act.f, act.c, act.dir};
        break;
      }
    }

    for (int nd = 0; nd < 4; nd++) {
      int nf = act.f + df[nd];
      int nc = act.c + dc[nd];
      if (!enRango(nf, nc) || laberinto[nf][nc] != CELDA_LIBRE) continue;

      int ng = act.g + costoDeGiro(act.dir, nd) + costoAvanzar();
      if (ng < gCost[nf][nc][nd]) {
        gCost[nf][nc][nd] = ng;
        padre[nf][nc][nd] = {act.f, act.c, act.dir};
        int h = buscarInicio ? (abs(nf - destF) + abs(nc - destC)) * costoAvanzar() : 0;
        abiertos.push({nf, nc, nd, ng, ng + h});
      }
    }
  }

  return reconstruirComandos(padre, objetivoAlcanzado);
}

bool ejecutarPlanComandos(const std::vector<Comando>& plan, bool enRetorno) {
  for (const auto& cmd : plan) {
    if (modoActual != MODO_MAPEO) { stopMotorsNow(); return false; }

    if (cmd.accion == GIRAR_DERECHA) {
      Estado prev = posActual;
      if (!ejecutarGiroCalibrado('R', tiempoGiro90DerMs, MODO_MAPEO)) return false;
      posActual.dir = (posActual.dir + 1) % 4;
      registrarPasoEnHistorial(prev, -1, -1);
      if (!enRetorno) escanearAlrededor(posActual);
    }
    else if (cmd.accion == GIRAR_IZQUIERDA) {
      Estado prev = posActual;
      if (!ejecutarGiroCalibrado('L', tiempoGiro90IzqMs, MODO_MAPEO)) return false;
      posActual.dir = (posActual.dir + 3) % 4;
      registrarPasoEnHistorial(prev, -1, -1);
      if (!enRetorno) escanearAlrededor(posActual);
    }
    else if (cmd.accion == MEDIA_VUELTA) {
      Estado prev = posActual;
      if (!ejecutarGiroCalibrado('R', tiempoGiro180Ms, MODO_MAPEO)) return false;
      posActual.dir = (posActual.dir + 2) % 4;
      registrarPasoEnHistorial(prev, -1, -1);
      if (!enRetorno) escanearAlrededor(posActual);
    }
    else if (cmd.accion == AVANZAR) {
      for (int paso = 0; paso < cmd.cantidad; paso++) {
        if (modoActual != MODO_MAPEO) { stopMotorsNow(); return false; }

        int sigF = posActual.f + df[posActual.dir];
        int sigC = posActual.c + dc[posActual.dir];

        distC = leerMedianaSensor(trigC, echoC);
        if (distC < umbralObstaculoCeldaCm) {
          stopMotorsNow();
          avisoTexto = "Obstáculo en (" + String(sigF) + "," + String(sigC) + ") - Replanificando";
          if (enRango(sigF, sigC)) {
            registrarPasoEnHistorial(posActual, sigF, sigC);
            laberinto[sigF][sigC] = CELDA_PARED;
          }
          return false;
        }

        // Frenar al final de cada celda si hay pausa >= 200 ms o si está en modo Paso a Paso
        bool frenarCadaCelda = (paso == cmd.cantidad - 1) || (tiempoPausaPasoMs >= 200) || modoPasoAPaso;
        int res = avanzarUnaCeldaCalibrada(MODO_MAPEO, frenarCadaCelda);
        if (res == 0) return false;
        if (res == -1) {
          if (enRango(sigF, sigC)) {
            registrarPasoEnHistorial(posActual, sigF, sigC);
            laberinto[sigF][sigC] = CELDA_PARED;
          }
          return false;
        }

        Estado prev = posActual;
        posActual.f = sigF;
        posActual.c = sigC;
        registrarPasoEnHistorial(prev, sigF, sigC);

        // Si está activo el modo Paso a Paso, pregunta si el avance estuvo bien antes de escanear
        if (!pedirConfirmacionDeAvance()) return false;

        if (!enRetorno) escanearAlrededor(posActual);
      }
    }
  }
  return true;
}

void reiniciarMapa() {
  for (int f = 0; f < MAX_DIM; f++)
    for (int c = 0; c < MAX_DIM; c++)
      laberinto[f][c] = CELDA_DESCONOCIDA;

  estadoInicioConfig.f = constrain(estadoInicioConfig.f, 0, filasActuales - 1);
  estadoInicioConfig.c = constrain(estadoInicioConfig.c, 0, colsActuales - 1);
  posActual = estadoInicioConfig;
  historialPasos.clear();
  esperandoConfirmacion = false;
}

void ejecutarMapeoAutonomo() {
  avisoTexto = "";
  escanearAlrededor(posActual);

  while (modoActual == MODO_MAPEO) {
    int dirDesconocidaLocal = -1;
    for (int d = 0; d < 4; d++) {
      int nf = posActual.f + df[d];
      int nc = posActual.c + dc[d];
      if (enRango(nf, nc) && laberinto[nf][nc] == CELDA_DESCONOCIDA) {
        dirDesconocidaLocal = d;
        break;
      }
    }

    if (dirDesconocidaLocal != -1) {
      Estado prev = posActual;
      int diff = (dirDesconocidaLocal - posActual.dir + 4) % 4;
      if (diff == 1)      { if (!ejecutarGiroCalibrado('R', tiempoGiro90DerMs, MODO_MAPEO)) return; posActual.dir = dirDesconocidaLocal; }
      else if (diff == 3) { if (!ejecutarGiroCalibrado('L', tiempoGiro90IzqMs, MODO_MAPEO)) return; posActual.dir = dirDesconocidaLocal; }
      else if (diff == 2) { if (!ejecutarGiroCalibrado('R', tiempoGiro180Ms, MODO_MAPEO))   return; posActual.dir = dirDesconocidaLocal; }
      registrarPasoEnHistorial(prev, -1, -1);
      escanearAlrededor(posActual);
      continue;
    }

    std::vector<Comando> plan = planificarAEstrella(posActual, false);

    if (plan.empty()) {
      break;
    }

    ejecutarPlanComandos(plan, false);
  }

  if (modoActual != MODO_MAPEO) {
    stopMotorsNow();
    return;
  }

  while (modoActual == MODO_MAPEO && (posActual.f != estadoInicioConfig.f || posActual.c != estadoInicioConfig.c)) {
    avisoTexto = "Mapeo completo: regresando al inicio (" + String(estadoInicioConfig.f) + "," + String(estadoInicioConfig.c) + ")...";
    std::vector<Comando> rutaRetorno = planificarAEstrella(posActual, true, estadoInicioConfig.f, estadoInicioConfig.c);

    if (rutaRetorno.empty()) {
      stopMotorsNow();
      avisoTexto = "Mapeo listo, pero sin ruta libre al inicio.";
      modoActual = MODO_MANUAL;
      return;
    }

    if (ejecutarPlanComandos(rutaRetorno, true)) {
      break;
    }
  }

  if (modoActual == MODO_MAPEO && posActual.f == estadoInicioConfig.f && posActual.c == estadoInicioConfig.c) {
    int diff = (estadoInicioConfig.dir - posActual.dir + 4) % 4;
    if (diff == 1)      { ejecutarGiroCalibrado('R', tiempoGiro90DerMs, MODO_MAPEO); posActual.dir = estadoInicioConfig.dir; }
    else if (diff == 3) { ejecutarGiroCalibrado('L', tiempoGiro90IzqMs, MODO_MAPEO); posActual.dir = estadoInicioConfig.dir; }
    else if (diff == 2) { ejecutarGiroCalibrado('R', tiempoGiro180Ms, MODO_MAPEO);   posActual.dir = estadoInicioConfig.dir; }

    stopMotorsNow();
    avisoTexto = "Mapeo terminado y de vuelta en el inicio.";
    modoActual = MODO_MANUAL;
  }
}

// ============================================================
// 9. PERSISTENCIA EN FLASH, SETUP Y LOOP PRINCIPAL
// ============================================================
void cargarConfiguracionFlash() {
  prefs.begin("carro", true);
  filasActuales          = prefs.getInt("f", 6);
  colsActuales           = prefs.getInt("c", 6);
  estadoInicioConfig.f   = prefs.getInt("sf", 0);
  estadoInicioConfig.c   = prefs.getInt("sc", 0);
  estadoInicioConfig.dir = prefs.getInt("sd", 1);
  tiempoPausaPasoMs      = prefs.getULong("tp", 1000);
  tiempoCeldaMs          = prefs.getULong("tc", 550);
  tiempoGiro90IzqMs      = prefs.getULong("t90l", 360);
  tiempoGiro90DerMs      = prefs.getULong("t90r", 360);
  tiempoGiro180Ms        = prefs.getULong("t180", 700);
  pwmCruceroIzq          = prefs.getInt("pwml", 230);
  pwmCruceroDer          = prefs.getInt("pwmr", 230);
  desfaseRectoMs         = prefs.getInt("desf", 0);
  factorCorreccionPct    = prefs.getInt("fac", 85);
  distSensorFrontalCm    = prefs.getFloat("dc", 22.0f);
  distParadaEmergenciaCm = prefs.getFloat("em", 16.0f);
  distSensorIzqCm        = prefs.getFloat("dl", 17.0f);
  distSensorDerCm        = prefs.getFloat("dr", 16.0f);
  umbralObstaculoCeldaCm = prefs.getFloat("uc", 28.0f);
  prefs.end();
}

void guardarConfiguracionFlash() {
  prefs.begin("carro", false);
  prefs.putInt("f", filasActuales);
  prefs.putInt("c", colsActuales);
  prefs.putInt("sf", estadoInicioConfig.f);
  prefs.putInt("sc", estadoInicioConfig.c);
  prefs.putInt("sd", estadoInicioConfig.dir);
  prefs.putULong("tp", tiempoPausaPasoMs);
  prefs.putULong("tc", tiempoCeldaMs);
  prefs.putULong("t90l", tiempoGiro90IzqMs);
  prefs.putULong("t90r", tiempoGiro90DerMs);
  prefs.putULong("t180", tiempoGiro180Ms);
  prefs.putInt("pwml", pwmCruceroIzq);
  prefs.putInt("pwmr", pwmCruceroDer);
  prefs.putInt("desf", desfaseRectoMs);
  prefs.putInt("fac", factorCorreccionPct);
  prefs.putFloat("dc", distSensorFrontalCm);
  prefs.putFloat("em", distParadaEmergenciaCm);
  prefs.putFloat("dl", distSensorIzqCm);
  prefs.putFloat("dr", distSensorDerCm);
  prefs.putFloat("uc", umbralObstaculoCeldaCm);
  prefs.end();
}

void setup() {
  pinMode(IN1, OUTPUT); digitalWrite(IN1, LOW);
  pinMode(IN2, OUTPUT); digitalWrite(IN2, LOW);
  pinMode(IN3, OUTPUT); digitalWrite(IN3, LOW);
  pinMode(IN4, OUTPUT); digitalWrite(IN4, LOW);

  Serial.begin(115200);

  esp_reset_reason_t motivo = esp_reset_reason();
  if (motivo == ESP_RST_BROWNOUT) {
    alertaBateria = true;
    estadoBateriaTexto = "Batería baja (Reinicio por voltaje)";
  } else {
    alertaBateria = false;
    estadoBateriaTexto = "Batería OK (Estable)";
  }

  ledcAttach(IN1, FREQ_PWM, RES_PWM);
  ledcAttach(IN2, FREQ_PWM, RES_PWM);
  ledcAttach(IN3, FREQ_PWM, RES_PWM);
  ledcAttach(IN4, FREQ_PWM, RES_PWM);
  stopMotorsNow();

  pinMode(trigL, OUTPUT); pinMode(echoL, INPUT);
  pinMode(trigC, OUTPUT); pinMode(echoC, INPUT);
  pinMode(trigR, OUTPUT); pinMode(echoR, INPUT);

  cargarConfiguracionFlash();
  reiniciarMapa();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, password);
  WiFi.setTxPower(WIFI_POWER_15dBm);

  server.on("/", []() { ultimaSenalWeb = millis(); server.send(200, "text/html", html_page); });

  server.on("/F", []() { ultimaSenalWeb = millis(); if (modoActual != MODO_PAUSA) modoActual = MODO_MANUAL; command = 'F'; server.send(200, "text/plain", "OK"); });
  server.on("/B", []() { ultimaSenalWeb = millis(); if (modoActual != MODO_PAUSA) modoActual = MODO_MANUAL; command = 'B'; server.send(200, "text/plain", "OK"); });
  server.on("/L", []() { ultimaSenalWeb = millis(); if (modoActual != MODO_PAUSA) modoActual = MODO_MANUAL; command = 'L'; server.send(200, "text/plain", "OK"); });
  server.on("/R", []() { ultimaSenalWeb = millis(); if (modoActual != MODO_PAUSA) modoActual = MODO_MANUAL; command = 'R'; server.send(200, "text/plain", "OK"); });
  server.on("/S", []() {
    ultimaSenalWeb = millis();
    esperandoConfirmacion = false;
    if (modoActual == MODO_MAPEO) {
      modoActual = MODO_PAUSA;
      misionPendiente = false;
      avisoTexto = "Mapeo en PAUSA";
    } else if (modoActual != MODO_PAUSA) {
      modoActual = MODO_MANUAL;
      avisoTexto = "";
    }
    command = 'S';
    stopMotorsNow();
    server.send(200, "text/plain", "OK");
  });

  server.on("/pause", []() {
    ultimaSenalWeb = millis();
    modoActual = MODO_PAUSA;
    esperandoConfirmacion = false;
    command = 'S';
    misionPendiente = false;
    stopMotorsNow();
    avisoTexto = "Mapeo en PAUSA - Listo para corregir";
    server.send(200, "text/plain", "OK");
  });

  server.on("/confirm", []() {
    ultimaSenalWeb = millis();
    if (server.hasArg("ok")) {
      int ok = server.arg("ok").toInt();
      if (ok == 1 || ok == -1) {
        respuestaConfirmacion = ok;
      }
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/undo", []() {
    ultimaSenalWeb = millis();
    deshacerUltimoPasoInterno();
    server.send(200, "text/plain", "OK");
  });

  server.on("/markfront", []() {
    ultimaSenalWeb = millis();
    if (server.hasArg("v")) {
      int v = server.arg("v").toInt();
      int nf = posActual.f + df[posActual.dir];
      int nc = posActual.c + dc[posActual.dir];
      if (enRango(nf, nc)) {
        laberinto[nf][nc] = (v == 1) ? CELDA_PARED : CELDA_LIBRE;
        avisoTexto = "Celda frontal (" + String(nf) + "," + String(nc) + ") marcada como " + (v == 1 ? "PARED" : "LIBRE");
      } else {
        avisoTexto = "La celda frontal está fuera del mapa";
      }
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/skipcalib", []() {
    ultimaSenalWeb = millis();
    calibracionInicialPendiente = false;
    server.send(200, "text/plain", "OK");
  });

  server.on("/reset", []() {
    ultimaSenalWeb = millis();
    modoActual = MODO_MANUAL;
    stopMotorsNow();
    reiniciarMapa();
    avisoTexto = "";
    server.send(200, "text/plain", "OK");
  });

  server.on("/resetmotors", []() {
    ultimaSenalWeb = millis();
    reiniciarSistemaMotores();
    server.send(200, "text/plain", "OK");
  });

  server.on("/setmode", []() {
    ultimaSenalWeb = millis();
    if (server.hasArg("m")) {
      int m = server.arg("m").toInt();
      if (server.hasArg("step")) {
        modoPasoAPaso = (server.arg("step") == "1");
      }
      if (m == MODO_MANUAL || m == MODO_MAPEO) {
        modoActual = m;
        esperandoConfirmacion = false;
        command = 'S';
        avisoTexto = "";
        stopMotorsNow();
        if (modoActual == MODO_MAPEO) misionPendiente = true;
      }
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/saveconfig", []() {
    ultimaSenalWeb = millis();
    bool cambioMapa = false;
    bool guardarFlash = (!server.hasArg("perm") || server.arg("perm") == "1");

    if (server.hasArg("f")) {
      int nf = constrain(server.arg("f").toInt(), 3, MAX_DIM);
      if (nf != filasActuales) { filasActuales = nf; cambioMapa = true; }
    }
    if (server.hasArg("c")) {
      int nc = constrain(server.arg("c").toInt(), 3, MAX_DIM);
      if (nc != colsActuales) { colsActuales = nc; cambioMapa = true; }
    }
    if (server.hasArg("sf")) {
      int nsf = constrain(server.arg("sf").toInt(), 0, filasActuales - 1);
      if (nsf != estadoInicioConfig.f) { estadoInicioConfig.f = nsf; cambioMapa = true; }
    }
    if (server.hasArg("sc")) {
      int nsc = constrain(server.arg("sc").toInt(), 0, colsActuales - 1);
      if (nsc != estadoInicioConfig.c) { estadoInicioConfig.c = nsc; cambioMapa = true; }
    }
    if (server.hasArg("sd")) {
      int nsd = constrain(server.arg("sd").toInt(), 0, 3);
      if (nsd != estadoInicioConfig.dir) { estadoInicioConfig.dir = nsd; cambioMapa = true; }
    }

    if (server.hasArg("tp"))   tiempoPausaPasoMs = constrain(server.arg("tp").toInt(), 100, 5000);
    if (server.hasArg("tc"))   tiempoCeldaMs     = constrain(server.arg("tc").toInt(), 100, 3000);
    if (server.hasArg("t90l")) tiempoGiro90IzqMs = constrain(server.arg("t90l").toInt(), 50, 2500);
    if (server.hasArg("t90r")) tiempoGiro90DerMs = constrain(server.arg("t90r").toInt(), 50, 2500);
    if (server.hasArg("t180")) tiempoGiro180Ms   = constrain(server.arg("t180").toInt(), 100, 4000);

    if (server.hasArg("pwml")) pwmCruceroIzq       = constrain(server.arg("pwml").toInt(), 60, 255);
    if (server.hasArg("pwmr")) pwmCruceroDer       = constrain(server.arg("pwmr").toInt(), 60, 255);
    if (server.hasArg("desf")) desfaseRectoMs      = constrain(server.arg("desf").toInt(), -150, 150);
    if (server.hasArg("fac"))  factorCorreccionPct = constrain(server.arg("fac").toInt(), 50, 98);

    if (server.hasArg("dc"))   distSensorFrontalCm    = constrain(server.arg("dc").toFloat(), 5.0f, 60.0f);
    if (server.hasArg("em"))   distParadaEmergenciaCm = constrain(server.arg("em").toFloat(), 5.0f, 45.0f);
    if (server.hasArg("dl"))   distSensorIzqCm        = constrain(server.arg("dl").toFloat(), 5.0f, 60.0f);
    if (server.hasArg("dr"))   distSensorDerCm        = constrain(server.arg("dr").toFloat(), 5.0f, 60.0f);
    if (server.hasArg("uc"))   umbralObstaculoCeldaCm = constrain(server.arg("uc").toFloat(), 10.0f, 80.0f);

    if (guardarFlash) {
      guardarConfiguracionFlash();
      calibracionInicialPendiente = false;
      avisoTexto = "Guardado en memoria permanente";
    }

    if (cambioMapa) {
      modoActual = MODO_MANUAL;
      stopMotorsNow();
      reiniciarMapa();
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/test", []() {
    ultimaSenalWeb = millis();
    if (server.hasArg("t")) {
      modoActual = MODO_MANUAL;
      command = 'S';
      stopMotorsNow();
      testPendiente = server.arg("t")[0];
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/state", []() {
    ultimaSenalWeb = millis();
    String json = "{\"L\":" + String(distL, 0) + ",\"C\":" + String(distC, 0) + ",\"R\":" + String(distR, 0);
    json += ",\"mode\":" + String(modoActual);
    json += ",\"stepMode\":" + String(modoPasoAPaso ? "true" : "false");
    json += ",\"waitConfirm\":" + String(esperandoConfirmacion ? "true" : "false");
    json += ",\"hist\":" + String(historialPasos.size());
    json += ",\"aviso\":\"" + avisoTexto + "\"";
    json += ",\"batWarn\":" + String(alertaBateria ? "true" : "false");
    json += ",\"batTxt\":\"" + estadoBateriaTexto + "\"";
    json += ",\"rssi\":" + String(wifiRssi);
    json += ",\"needCalib\":" + String(calibracionInicialPendiente ? "true" : "false");
    json += ",\"filas\":" + String(filasActuales) + ",\"cols\":" + String(colsActuales);
    json += ",\"sf\":" + String(estadoInicioConfig.f) + ",\"sc\":" + String(estadoInicioConfig.c) + ",\"sd\":" + String(estadoInicioConfig.dir);
    json += ",\"tp\":" + String(tiempoPausaPasoMs);
    json += ",\"tc\":" + String(tiempoCeldaMs) + ",\"t90l\":" + String(tiempoGiro90IzqMs) + ",\"t90r\":" + String(tiempoGiro90DerMs) + ",\"t180\":" + String(tiempoGiro180Ms);
    json += ",\"pwml\":" + String(pwmCruceroIzq) + ",\"pwmr\":" + String(pwmCruceroDer) + ",\"desf\":" + String(desfaseRectoMs) + ",\"fac\":" + String(factorCorreccionPct);
    json += ",\"dc\":" + String(distSensorFrontalCm, 0) + ",\"em\":" + String(distParadaEmergenciaCm, 0) + ",\"dl\":" + String(distSensorIzqCm, 0) + ",\"dr\":" + String(distSensorDerCm, 0) + ",\"uc\":" + String(umbralObstaculoCeldaCm, 0);
    json += ",\"rf\":" + String(posActual.f) + ",\"rc\":" + String(posActual.c) + ",\"rd\":" + String(posActual.dir);
    json += ",\"map\":[";
    for (int f = 0; f < filasActuales; f++) {
      json += "[";
      for (int c = 0; c < colsActuales; c++) {
        json += String(laberinto[f][c]) + (c < colsActuales - 1 ? "," : "");
      }
      json += "]" + String(f < filasActuales - 1 ? "," : "");
    }
    json += "]}";
    server.send(200, "application/json", json);
  });

  server.begin();
  ultimaSenalWeb = millis();
}

void loop() {
  server.handleClient();
  updateSensors();
  actualizarDiagnosticoSistema();

  if (testPendiente != 'N') {
    char t = testPendiente;
    testPendiente = 'N';
    ejecutarPruebaCalibracion(t);
    return;
  }

  if (modoActual == MODO_MAPEO) {
    if (misionPendiente) {
      misionPendiente = false;
      ejecutarMapeoAutonomo();
    }
  } 
  else if (modoActual == MODO_PAUSA) {
    if (command != 'S' && (millis() - ultimaSenalWeb > 800)) {
      command = 'S';
    }
    executeMotion(command);
  }
  else {
    if (command != 'S' && (millis() - ultimaSenalWeb > 800)) {
      command = 'S';
      avisoTexto = "Señal Wi-Fi débil - Frenado por seguridad";
    }

    char desiredMotion = command;
    if (avisoTexto.startsWith("No puedo") || avisoTexto.startsWith("Bloqueado") || avisoTexto.startsWith("Motores reiniciados")) {
      if (command != 'S') avisoTexto = "";
    }

    if (command == 'F' && peligroFrontalOEsquina()) {
      desiredMotion = 'S';
      avisoTexto = "No puedo avanzar: esquina o muro (" + String(distC, 0) + " cm)";
    } else if (command == 'L' && distL < distSensorIzqCm) {
      desiredMotion = 'S';
      avisoTexto = "Bloqueado a la izquierda (" + String(distL, 0) + " cm)";
    } else if (command == 'R' && distR < distSensorDerCm) {
      desiredMotion = 'S';
      avisoTexto = "Bloqueado a la derecha (" + String(distR, 0) + " cm)";
    }

    executeMotion(desiredMotion);
  }
}