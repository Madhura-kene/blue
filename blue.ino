// QuadrupedFull: ESP32-C3 Mini + PCA9685 + 8 servos, Sesame-style dashboard
// Poses (same names as the Sesame robot): rest, stand, wave, dance, swim, point, pushup,
// bow, cute, freaky, worm, shake, shrug, dead, crab. Extra emotes: sit, beg, highfive, stretch,
// nod, scared, march, sway, bounce, faint, shimmy, kick, ball (curl up; 'stand' unrolls).
// Drive: forward, backward, left, right.
//
// Connect to Wi-Fi "Quadruped" (password 12345678), then open http://192.168.4.1
//
// Wiring: C3 3V3->PCA VCC, GND->GND, GPIO4->SDA, GPIO5->SCL
//         5V 3A supply -> PCA9685 V+ / GND (shared ground with the C3)
// Channels: 0 FL hip, 1 FL knee, 2 FR hip, 3 FR knee, 4 BL hip, 5 BL knee, 6 BR hip, 7 BR knee
//
// Serial (115200): any pose name, forward, backward, left, right, stop,
//   trim <0-7> <deg>, rev <0-7> <0/1>, angle <0-7> <0-180>, test <0-7>, testall,
//   leg <0-3>, save, reset, help

#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <Adafruit_PWMServoDriver.h>

// Types first, so the Arduino auto-generated prototypes can see them
struct Pose { int8_t d[8]; uint16_t hold; };
struct Anim { const char* name; const Pose* p; uint8_t n; uint8_t loops; bool stay; };

#define I2C_SDA 4
#define I2C_SCL 5

Adafruit_PWMServoDriver pwm(0x40);
WebServer server(80);
Preferences prefs;

const char* AP_SSID = "Quadruped";
const char* AP_PASS = "12345678";   // at least 8 characters

// ---------- Tuning ----------
const int SERVOMIN = 150;          // pulse for 0 deg
const int SERVOMAX = 600;          // pulse for 180 deg
const int KNEE_LIFT = 30;          // degrees the knee lifts a foot while walking
const uint16_t TICK_MS = 15;
const int NS = 8;                  // number of servos

int   hipSwing = 20;               // stride size in degrees (dashboard slider)
float stepDeg  = 2.0;              // degrees per tick = speed (dashboard slider)
int   holdPct  = 100;              // pose pause, 50-200 percent (dashboard slider)

// Per-servo trim (degrees) and reverse flag, both saved to flash.
// Default: knees reversed so a positive knee value lifts the foot; right side hips mirrored.
const uint8_t INV_DEFAULT[NS] = {0, 1, 1, 0, 0, 1, 1, 0};
int8_t  trimDeg[NS] = {0, 0, 0, 0, 0, 0, 0, 0};
uint8_t inv[NS]     = {0, 1, 1, 0, 0, 1, 1, 0};

// ---------- State ----------
float cur[NS], tgt[NS];
enum Mode { IDLE, WALK, ANIM, TEST };
Mode mode = IDLE;
String lastCmd = "stand";
int dirSign = 1;                   // 1 = forward, -1 = backward
float scaleL = 1.0, scaleR = 1.0;  // stride scale per side (turning)
int frameIdx = 0;
unsigned long lastTick = 0;
String line = "";

// Legs: 0 FL, 1 FR, 2 BL, 3 BR. Pair A = FL+BR, pair B = FR+BL.
bool isPairA(int l) { return l == 0 || l == 3; }
bool isLeft(int l)  { return l == 0 || l == 2; }

// ---------- Servo output ----------
void writeServo(int ch, float angle) {
  angle += trimDeg[ch];
  angle = constrain(angle, 0, 180);
  if (inv[ch]) angle = 180 - angle;
  int pulse = map((int)angle, 0, 180, SERVOMIN, SERVOMAX);
  pwm.setPWM(ch, 0, pulse);
}

void setAll(float hip, float knee) {
  for (int l = 0; l < 4; l++) {
    tgt[l * 2] = hip;
    tgt[l * 2 + 1] = knee;
  }
}

bool atTarget() {
  for (int i = 0; i < NS; i++) if (fabs(cur[i] - tgt[i]) > 0.5) return false;
  return true;
}

void updateServos() {
  if (millis() - lastTick < TICK_MS) return;
  lastTick = millis();
  for (int i = 0; i < NS; i++) {
    float d = tgt[i] - cur[i];
    if (fabs(d) > stepDeg) cur[i] += (d > 0 ? stepDeg : -stepDeg);
    else cur[i] = tgt[i];
    writeServo(i, cur[i]);
  }
}

// ---------- Calibration storage ----------
void loadCalib() {
  prefs.begin("quad", true);
  if (prefs.getBytesLength("trim") == NS) prefs.getBytes("trim", trimDeg, NS);
  if (prefs.getBytesLength("inv") == NS) prefs.getBytes("inv", inv, NS);
  prefs.end();
}

void saveCalib() {
  prefs.begin("quad", false);
  prefs.putBytes("trim", trimDeg, NS);
  prefs.putBytes("inv", inv, NS);
  prefs.end();
}

void resetCalib() {
  for (int i = 0; i < NS; i++) { trimDeg[i] = 0; inv[i] = INV_DEFAULT[i]; }
  saveCalib();
}

// ---------- Walking: trot gait, 6 frames ----------
struct Frame { int8_t hipA, hipB; bool liftA, liftB; };
const Frame frames[6] = {
  {-1, +1, true,  false},
  {+1, -1, true,  false},
  {+1, -1, false, false},
  {+1, -1, false, true },
  {-1, +1, false, true },
  {-1, +1, false, false},
};

void applyFrame(int f) {
  for (int l = 0; l < 4; l++) {
    bool A = isPairA(l);
    int hipDir = A ? frames[f].hipA : frames[f].hipB;
    bool lift = A ? frames[f].liftA : frames[f].liftB;
    float scale = isLeft(l) ? scaleL : scaleR;
    tgt[l * 2]     = 90 + dirSign * hipDir * hipSwing * scale;
    tgt[l * 2 + 1] = 90 + (lift ? KNEE_LIFT : 0);
  }
}

void startWalk(int d, float sl, float sr) {
  dirSign = d; scaleL = sl; scaleR = sr;
  frameIdx = 0;
  mode = WALK;
}

// ---------- Poses and emotes (keyframe animations) ----------
// Each pose = offsets from stand for [FLhip, FLknee, FRhip, FRknee, BLhip, BLknee, BRhip, BRknee]
// Hip + = forward, knee + = lift/fold. hold = ms to stay in the pose.
// Back legs fold the OPPOSITE way to the front legs so they lie flat behind the body
// in rest / dead / wave. Raise it to lay them flatter, flip the sign if they fold the wrong way.
const int BACK_FLAT = 80;
const Pose STAND_P[]  = { {{0,0, 0,0, 0,0, 0,0}, 0} };
const Pose REST_P[]   = { {{0,40, 0,40, 0,-BACK_FLAT, 0,-BACK_FLAT}, 0} };
const Pose DEAD_P[]   = { {{0,60, 0,60, 0,-BACK_FLAT, 0,-BACK_FLAT}, 0} };
const Pose WAVE_P[]   = { {{0,0, 25,45, 0,-BACK_FLAT, 0,-BACK_FLAT}, 200}, {{0,0, -25,45, 0,-BACK_FLAT, 0,-BACK_FLAT}, 200} };
const Pose DANCE_P[]  = { {{15,0, -15,0, -15,0, 15,0}, 150}, {{-15,0, 15,0, 15,0, -15,0}, 150},
                          {{0,25, 0,25, 0,25, 0,25}, 200}, {{0,0, 0,0, 0,0, 0,0}, 200} };
const Pose SWIM_P[]   = { {{20,30, -20,30, -20,30, 20,30}, 200}, {{-20,30, 20,30, 20,30, -20,30}, 200} };
const Pose POINT_P[]  = { {{30,30, 0,0, 0,0, 0,0}, 1500} };
const Pose PUSH_P[]   = { {{0,35, 0,35, 0,35, 0,35}, 400}, {{0,0, 0,0, 0,0, 0,0}, 400} };
const Pose BOW_P[]    = { {{0,35, 0,35, 0,0, 0,0}, 1200} };
const Pose CUTE_P[]   = { {{10,15, -10,15, 0,0, 0,0}, 300}, {{-10,15, 10,15, 0,0, 0,0}, 300} };
const Pose FREAKY_P[] = { {{15,10, -15,10, -15,10, 15,10}, 80}, {{-15,0, 15,0, 15,0, -15,0}, 80} };
const Pose WORM_P[]   = { {{0,30, 0,30, 0,0, 0,0}, 250}, {{0,0, 0,0, 0,0, 0,0}, 150},
                          {{0,0, 0,0, 0,30, 0,30}, 250}, {{0,0, 0,0, 0,0, 0,0}, 150} };
const Pose SHAKE_P[]  = { {{12,0, 12,0, 12,0, 12,0}, 120}, {{-12,0, -12,0, -12,0, -12,0}, 120} };
const Pose SHRUG_P[]  = { {{0,40, 0,40, 0,0, 0,0}, 600}, {{0,0, 0,0, 0,0, 0,0}, 300} };
const Pose CRAB_P[]   = { {{15,20, -15,0, 15,20, -15,0}, 250}, {{-15,0, 15,20, -15,0, 15,20}, 250} };

// ---- New emotes ----
// Ball mode tuning: knees fold the legs in, hips pull the feet together under the belly.
// If a leg curls the wrong way flip its sign; if it strains or hits the body, lower the number.
const int BALL_KNEE_F = 80;   // front knees (+ folds up)
const int BALL_KNEE_B = 80;   // back knees (applied negative, same side as BACK_FLAT)
const int BALL_HIP    = 25;   // front hips go back, back hips go forward

const Pose SIT_P[]      = { {{0,0, 0,0, 0,-BACK_FLAT, 0,-BACK_FLAT}, 0} };
const Pose BEG_P[]      = { {{25,45, 25,45, 0,-BACK_FLAT, 0,-BACK_FLAT}, 300},
                            {{15,25, 15,25, 0,-BACK_FLAT, 0,-BACK_FLAT}, 300} };
const Pose HIGHFIVE_P[] = { {{0,0, 35,20, 0,-BACK_FLAT, 0,-BACK_FLAT}, 1500} };
const Pose STRETCH_P[]  = { {{0,50, 0,50, 0,0, 0,0}, 1400}, {{25,50, 25,50, 0,0, 0,0}, 800},
                            {{0,0, 0,0, 0,0, 0,0}, 300} };
const Pose NOD_P[]      = { {{0,25, 0,25, 0,0, 0,0}, 250}, {{0,0, 0,0, 0,0, 0,0}, 250} };
const Pose SCARED_P[]   = { {{6,35, -6,35, -6,-35, 6,-35}, 40}, {{-6,35, 6,35, 6,-35, -6,-35}, 40} };
const Pose MARCH_P[]    = { {{0,25, 0,0, 0,0, 0,25}, 150}, {{0,0, 0,25, 0,25, 0,0}, 150} };
const Pose SWAY_P[]     = { {{12,0, 12,0, 12,0, 12,0}, 400}, {{-12,0, -12,0, -12,0, -12,0}, 400} };
const Pose BOUNCE_P[]   = { {{0,20, 0,20, 0,20, 0,20}, 120}, {{0,0, 0,0, 0,0, 0,0}, 120} };
const Pose FAINT_P[]    = { {{0,30, 0,30, 0,-40, 0,-40}, 500},
                            {{0,60, 0,60, 0,-BACK_FLAT, 0,-BACK_FLAT}, 1200} };
const Pose SHIMMY_P[]   = { {{0,0, 0,0, 20,0, -20,0}, 100}, {{0,0, 0,0, -20,0, 20,0}, 100} };
const Pose KICK_P[]     = { {{0,0, 0,0, -35,30, 0,0}, 200}, {{0,0, 0,0, 10,0, 0,0}, 150},
                            {{0,0, 0,0, 0,0, -35,30}, 200}, {{0,0, 0,0, 0,0, 10,0}, 150} };
const Pose BALL_P[]     = { {{0,35, 0,35, 0,-35, 0,-35}, 500},
                            {{-BALL_HIP,BALL_KNEE_F, -BALL_HIP,BALL_KNEE_F,
                               BALL_HIP,-BALL_KNEE_B, BALL_HIP,-BALL_KNEE_B}, 800} };

const Anim ANIMS[] = {
  {"stand",  STAND_P,  1, 1, true },
  {"rest",   REST_P,   1, 1, true },
  {"dead",   DEAD_P,   1, 1, true },
  {"wave",   WAVE_P,   2, 4, false},
  {"dance",  DANCE_P,  4, 4, false},
  {"swim",   SWIM_P,   2, 6, false},
  {"point",  POINT_P,  1, 1, false},
  {"pushup", PUSH_P,   2, 4, false},
  {"bow",    BOW_P,    1, 1, false},
  {"cute",   CUTE_P,   2, 3, false},
  {"freaky", FREAKY_P, 2, 8, false},
  {"worm",   WORM_P,   4, 4, false},
  {"shake",  SHAKE_P,  2, 6, false},
  {"shrug",  SHRUG_P,  2, 2, false},
  {"crab",   CRAB_P,   2, 6, false},
  {"sit",      SIT_P,       1, 1, true },
  {"beg",      BEG_P,       2, 5, false},
  {"highfive", HIGHFIVE_P,  1, 1, false},
  {"stretch",  STRETCH_P,   3, 1, false},
  {"nod",      NOD_P,       2, 3, false},
  {"scared",   SCARED_P,    2, 20, false},
  {"march",    MARCH_P,     2, 8, false},
  {"sway",     SWAY_P,      2, 4, false},
  {"bounce",   BOUNCE_P,    2, 6, false},
  {"faint",    FAINT_P,     2, 1, true },
  {"shimmy",   SHIMMY_P,    2, 8, false},
  {"kick",     KICK_P,      4, 3, false},
  {"ball",     BALL_P,      2, 1, true },
};
const int ANIM_COUNT = sizeof(ANIMS) / sizeof(ANIMS[0]);

const Anim* anim = nullptr;
uint8_t animPose = 0, animLoop = 0;
bool holding = false;
unsigned long holdUntil = 0;

void applyPose(const Pose &p) {
  for (int i = 0; i < NS; i++) tgt[i] = 90 + p.d[i];
}

void startAnim(const Anim *a) {
  anim = a;
  animPose = 0; animLoop = 0; holding = false;
  applyPose(anim->p[0]);
  mode = ANIM;
}

void animStep() {
  if (!atTarget()) return;
  if (!holding) {
    holding = true;
    holdUntil = millis() + (uint32_t)anim->p[animPose].hold * holdPct / 100;
    return;
  }
  if (millis() < holdUntil) return;
  holding = false;
  animPose++;
  if (animPose >= anim->n) {
    animPose = 0;
    animLoop++;
    if (animLoop >= anim->loops) {
      mode = IDLE;
      if (!anim->stay) {            // one-shot emotes return to standing
        setAll(90, 90);
        lastCmd = "stand";
      }
      return;
    }
  }
  applyPose(anim->p[animPose]);
}

// ---------- Single-leg test ----------
Pose legP[5];
Anim legA = {"leg", legP, 5, 2, false};

void startLegTest(int leg) {
  memset(legP, 0, sizeof(legP));
  int h = leg * 2, k = leg * 2 + 1;
  legP[0].d[k] = KNEE_LIFT;                          legP[0].hold = 300;
  legP[1].d[k] = KNEE_LIFT; legP[1].d[h] = hipSwing;  legP[1].hold = 300;
  legP[2].d[h] = hipSwing;                           legP[2].hold = 300;
  legP[3].d[h] = -hipSwing;                          legP[3].hold = 300;
  legP[4].hold = 300;
  startAnim(&legA);
}

// ---------- Servo test (wiggle one servo, or all one after another) ----------
const int8_t TEST_SEQ[3] = {-30, +30, 0};
int testCh = 0;
bool testAllMode = false;
uint8_t testStep = 0;
bool testHolding = false;
unsigned long testHoldUntil = 0;

void startTest(int ch, bool all) {
  testAllMode = all;
  testCh = ch;
  testStep = 0;
  testHolding = false;
  setAll(90, 90);
  tgt[testCh] = 90 + TEST_SEQ[0];
  mode = TEST;
}

void testTick() {
  if (!atTarget()) return;
  if (!testHolding) {
    testHolding = true;
    testHoldUntil = millis() + 500;
    return;
  }
  if (millis() < testHoldUntil) return;
  testHolding = false;
  testStep++;
  if (testStep >= 3) {
    testStep = 0;
    if (testAllMode && testCh < 7) {
      testCh++;
    } else {
      mode = IDLE;
      lastCmd = "test done";
      return;
    }
  }
  tgt[testCh] = 90 + TEST_SEQ[testStep];
}

// ---------- Commands ----------
void printHelp() {
  Serial.println("Drive:  forward backward left right stop");
  Serial.println("Poses:  rest stand wave dance swim point pushup bow cute freaky worm shake shrug dead crab");
  Serial.println("More:   sit beg highfive stretch nod scared march sway bounce faint shimmy kick ball");
  Serial.println("Servos: trim <0-7> <-30..30>, rev <0-7> <0/1>, angle <0-7> <0-180>, save, reset");
  Serial.println("Test:   test <0-7>, testall, leg <0-3> (0 FL, 1 FR, 2 BL, 3 BR)");
}

bool handleCommand(String c) {
  c.toLowerCase();
  c.trim();
  if (c.length() == 0) return false;

  // aliases
  if (c == "back") c = "backward";
  if (c == "walk") c = "forward";
  if (c == "push") c = "pushup";
  if (c == "center") c = "stand";
  if (c == "hi" || c == "hello") c = "wave";
  if (c == "curl") c = "ball";
  if (c == "unroll") c = "stand";
  if (c == "high5") c = "highfive";
  if (c == "yes") c = "nod";

  int ch, v;
  if (c.startsWith("trim ")) {
    if (sscanf(c.c_str(), "trim %d %d", &ch, &v) == 2 && ch >= 0 && ch < NS) {
      trimDeg[ch] = constrain(v, -30, 30);
      Serial.printf("trim[%d] = %d\n", ch, trimDeg[ch]);
      return true;
    }
    return false;
  }
  if (c.startsWith("rev ")) {
    if (sscanf(c.c_str(), "rev %d %d", &ch, &v) == 2 && ch >= 0 && ch < NS) {
      inv[ch] = v ? 1 : 0;
      Serial.printf("reverse[%d] = %d\n", ch, inv[ch]);
      return true;
    }
    return false;
  }
  if (c.startsWith("angle ")) {
    if (sscanf(c.c_str(), "angle %d %d", &ch, &v) == 2 && ch >= 0 && ch < NS) {
      mode = IDLE;
      tgt[ch] = constrain(v, 0, 180);
      lastCmd = "angle " + String(ch) + " " + String(v);
      return true;
    }
    return false;
  }
  if (c.startsWith("leg ")) {
    if (sscanf(c.c_str(), "leg %d", &ch) == 1 && ch >= 0 && ch < 4) {
      startLegTest(ch);
      lastCmd = "leg " + String(ch);
      return true;
    }
    return false;
  }
  if (c == "testall") {
    startTest(0, true);
    lastCmd = "test all";
    return true;
  }
  if (c.startsWith("test ")) {
    if (sscanf(c.c_str(), "test %d", &ch) == 1 && ch >= 0 && ch < NS) {
      startTest(ch, false);
      lastCmd = "test " + String(ch);
      return true;
    }
    return false;
  }
  if (c == "save")  { saveCalib();  Serial.println("Calibration saved"); return true; }
  if (c == "reset") { resetCalib(); Serial.println("Calibration reset");  return true; }
  if (c == "help")  { printHelp(); return true; }

  // poses and emotes
  for (int i = 0; i < ANIM_COUNT; i++) {
    if (c == ANIMS[i].name) {
      startAnim(&ANIMS[i]);
      lastCmd = ANIMS[i].name;
      Serial.println("OK: " + lastCmd);
      return true;
    }
  }

  // driving
  if (c == "forward")       startWalk(1, 1.0, 1.0);
  else if (c == "backward") startWalk(-1, 1.0, 1.0);
  else if (c == "left")     startWalk(1, 0.3, 1.0);
  else if (c == "right")    startWalk(1, 1.0, 0.3);
  else if (c == "stop")     { mode = IDLE; setAll(90, 90); }
  else return false;

  lastCmd = c;
  Serial.println("OK: " + lastCmd);
  return true;
}

void readSerial() {
  while (Serial.available()) {
    char chr = Serial.read();
    if (chr == '\n' || chr == '\r') {
      handleCommand(line);
      line = "";
    } else {
      line += chr;
      if (line.length() > 60) line = "";
    }
  }
}

// ---------- Web dashboard ----------
const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Quadruped</title>
<style>
  body{font-family:system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:16px;max-width:480px;margin:auto}
  h1{font-size:20px;margin:0 0 12px}
  h2{font-size:14px;color:#999;margin:18px 0 8px;font-weight:600}
  .status{background:#1c1c1c;border-radius:10px;padding:12px;display:flex;justify-content:space-between}
  .grid{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}
  .grid4{display:grid;grid-template-columns:repeat(4,1fr);gap:8px}
  button{background:#2a2a2a;color:#eee;border:0;border-radius:10px;padding:16px 0;font-size:15px}
  button:active{background:#3b82f6}
  .stop{background:#b91c1c}
  .save{background:#15803d;width:100%;margin-top:10px}
  .blank{visibility:hidden}
  .mini{padding:6px 14px;font-size:13px}
  .grid4 button{padding:12px 0;font-size:12px}
  #pgrid button{text-transform:capitalize}
  .card{background:#1c1c1c;border-radius:10px;padding:12px}
  label{display:flex;justify-content:space-between;align-items:center;font-size:14px;margin-bottom:6px}
  input[type=range],select{width:100%}
  select{background:#2a2a2a;color:#eee;border:0;border-radius:8px;padding:10px;margin-bottom:10px}
</style></head><body>
<h1>Quadruped dashboard</h1>
<div class="status"><span>State: <b id="mode">-</b></span><span>Last: <b id="cmd">-</b></span></div>

<h2>DRIVE</h2>
<div class="grid">
  <button class="blank"></button><button onclick="s('forward')">Forward</button><button class="blank"></button>
  <button onclick="s('left')">Left</button><button class="stop" onclick="s('stop')">Stop</button><button onclick="s('right')">Right</button>
  <button class="blank"></button><button onclick="s('backward')">Backward</button><button class="blank"></button>
</div>

<h2>POSES AND EMOTES</h2>
<div class="grid" id="pgrid"></div>

<h2>MOTORS, ONE LEG AT A TIME</h2>
<div id="legs"></div>

<h2>SETTINGS</h2>
<div class="card">
  <label>Speed <span id="sv">2</span></label>
  <input type="range" id="speed" min="1" max="5" step="0.5" value="2" onchange="t()">
  <label style="margin-top:12px">Stride <span id="tv">20</span>&deg;</label>
  <input type="range" id="stride" min="5" max="35" step="1" value="20" onchange="t()">
  <label style="margin-top:12px">Pose pause <span id="pv">100</span>%</label>
  <input type="range" id="pause" min="50" max="200" step="10" value="100" onchange="t()">
</div>

<h2>CALIBRATION</h2>
<div class="card">
  <select id="sel" onchange="pick()"></select>
  <label>Trim <span id="trv">0</span>&deg;</label>
  <input type="range" id="trim" min="-30" max="30" step="1" value="0"
    oninput="trv.textContent=this.value" onchange="tr()">
  <label style="margin-top:10px"><span>Reverse this servo</span><input type="checkbox" id="rev" onchange="rv()"></label>
  <h2 style="margin:14px 0 8px">Wiggle a servo to find it</h2>
  <div class="grid4" id="wgrid"></div>
  <div class="grid" style="margin-top:8px">
    <button class="mini" onclick="s('testall')">Wiggle all</button>
    <button class="mini" onclick="s('stand')">Center all</button>
    <button class="mini stop" onclick="s('stop')">Stop</button>
  </div>
  <button class="save" onclick="fetch('/save');this.textContent='Saved';setTimeout(()=>this.textContent='Save calibration',1200)">Save calibration</button>
  <button class="save" style="background:#444" onclick="if(confirm('Reset all trims and directions?'))fetch('/reset').then(r=>r.json()).then(show)">Reset calibration</button>
</div>

<script>
const names=['FL hip','FL knee','FR hip','FR knee','BL hip','BL knee','BR hip','BR knee'];
const poses=['rest','stand','wave','dance','swim','point','pushup','bow','cute','freaky','worm','shake','shrug','dead','crab','sit','beg','highfive','stretch','nod','scared','march','sway','bounce','faint','shimmy','kick','ball'];
let trims=[0,0,0,0,0,0,0,0],invs=[0,1,1,0,0,1,1,0];

poses.forEach(p=>{let b=document.createElement('button');b.textContent=p;b.onclick=()=>s(p);pgrid.appendChild(b);});

names.forEach((n,i)=>{
  let o=document.createElement('option');o.value=i;o.textContent=i+': '+n;sel.appendChild(o);
  let b=document.createElement('button');b.textContent=i+' '+n;b.onclick=()=>s('test '+i);wgrid.appendChild(b);});

['Front-left','Front-right','Back-left','Back-right'].forEach((nm,l)=>{
  let d=document.createElement('div');d.className='card';d.style.marginBottom='10px';
  let hd=document.createElement('label');hd.innerHTML='<b>'+nm+'</b>';
  let tb=document.createElement('button');tb.textContent='Test leg';tb.className='mini';tb.onclick=()=>s('leg '+l);
  hd.appendChild(tb);d.appendChild(hd);
  [['Hip',l*2],['Knee',l*2+1]].forEach(([lbl,ch])=>{
    let lab=document.createElement('label');lab.innerHTML=lbl+' (motor '+ch+') <span>90</span>&deg;';
    let r=document.createElement('input');r.type='range';r.min=40;r.max=140;r.value=90;
    r.oninput=()=>{lab.querySelector('span').textContent=r.value;};
    r.onchange=()=>la(ch,r.value);
    d.appendChild(lab);d.appendChild(r);});
  legs.appendChild(d);});

function resetSliders(){document.querySelectorAll('#legs input').forEach(r=>{r.value=90;r.oninput();});}
function la(ch,v){fetch('/angle?ch='+ch+'&v='+v).then(r=>r.json()).then(show);}
function pick(){trim.value=trims[sel.value];trv.textContent=trim.value;rev.checked=!!invs[sel.value];}
function show(d){mode.textContent=d.mode;cmd.textContent=d.cmd;
  if(document.activeElement!==speed){speed.value=d.speed;sv.textContent=d.speed;}
  if(document.activeElement!==stride){stride.value=d.stride;tv.textContent=d.stride;}
  if(document.activeElement!==pause){pause.value=d.pause;pv.textContent=d.pause;}
  trims=d.trim;invs=d.inv;
  if(document.activeElement!==trim&&document.activeElement!==rev)pick();}
function s(c){fetch('/cmd?c='+encodeURIComponent(c)).then(r=>r.json()).then(show);
  if(['stand','stop','rest'].includes(c))resetSliders();}
function t(){sv.textContent=speed.value;tv.textContent=stride.value;pv.textContent=pause.value;
  fetch('/set?speed='+speed.value+'&stride='+stride.value+'&pause='+pause.value).then(r=>r.json()).then(show);}
function tr(){fetch('/trim?ch='+sel.value+'&v='+trim.value).then(r=>r.json()).then(show);}
function rv(){fetch('/inv?ch='+sel.value+'&v='+(rev.checked?1:0)).then(r=>r.json()).then(show);}
function poll(){fetch('/status').then(r=>r.json()).then(show).catch(()=>{});}
poll();setInterval(poll,1500);
</script></body></html>
)rawliteral";

String arrJson(const int8_t *a) {
  String r = "[";
  for (int i = 0; i < NS; i++) { r += String(a[i]); if (i < NS - 1) r += ","; }
  return r + "]";
}

String arrJsonU(const uint8_t *a) {
  String r = "[";
  for (int i = 0; i < NS; i++) { r += String(a[i]); if (i < NS - 1) r += ","; }
  return r + "]";
}

void sendStatus() {
  const char* m = (mode == WALK) ? "walking" : (mode == ANIM) ? "posing" :
                  (mode == TEST) ? "testing" : "idle";
  String j = "{\"mode\":\"" + String(m) + "\",\"cmd\":\"" + lastCmd +
             "\",\"speed\":" + String(stepDeg, 1) + ",\"stride\":" + String(hipSwing) +
             ",\"pause\":" + String(holdPct) +
             ",\"trim\":" + arrJson(trimDeg) + ",\"inv\":" + arrJsonU(inv) + "}";
  server.send(200, "application/json", j);
}

void setupWeb() {
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/cmd", []() {
    handleCommand(server.arg("c"));
    sendStatus();
  });
  server.on("/set", []() {
    if (server.hasArg("speed"))  stepDeg  = constrain(server.arg("speed").toFloat(), 1.0, 5.0);
    if (server.hasArg("stride")) hipSwing = constrain(server.arg("stride").toInt(), 5, 35);
    if (server.hasArg("pause"))  holdPct  = constrain(server.arg("pause").toInt(), 50, 200);
    sendStatus();
  });
  server.on("/angle", []() {
    int ch = server.arg("ch").toInt();
    if (ch >= 0 && ch < NS) {
      mode = IDLE;
      tgt[ch] = constrain(server.arg("v").toInt(), 0, 180);
      lastCmd = "motor " + String(ch) + " " + server.arg("v");
    }
    sendStatus();
  });
  server.on("/trim", []() {
    int ch = server.arg("ch").toInt();
    if (ch >= 0 && ch < NS) trimDeg[ch] = constrain(server.arg("v").toInt(), -30, 30);
    sendStatus();
  });
  server.on("/inv", []() {
    int ch = server.arg("ch").toInt();
    if (ch >= 0 && ch < NS) inv[ch] = server.arg("v").toInt() ? 1 : 0;
    sendStatus();
  });
  server.on("/save",  []() { saveCalib();  sendStatus(); });
  server.on("/reset", []() { resetCalib(); sendStatus(); });
  server.on("/status", sendStatus);
  server.begin();
}

void setup() {
  Serial.begin(115200);
  loadCalib();
  Wire.begin(I2C_SDA, I2C_SCL);
  pwm.begin();
  pwm.setOscillatorFrequency(27000000);
  pwm.setPWMFreq(50);
  delay(10);

  // Power servos up one at a time to avoid a current spike
  for (int i = 0; i < NS; i++) {
    cur[i] = tgt[i] = 90;
    writeServo(i, 90);
    delay(120);
  }

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  // If your phone can't join the Wi-Fi (some C3 SuperMini boards), uncomment:
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  setupWeb();
  Serial.print("Dashboard: http://");
  Serial.println(WiFi.softAPIP());
  printHelp();
}

void loop() {
  server.handleClient();
  readSerial();

  if (mode == WALK && atTarget()) {
    applyFrame(frameIdx);
    frameIdx = (frameIdx + 1) % 6;
  } else if (mode == ANIM) {
    animStep();
  } else if (mode == TEST) {
    testTick();
  }
  updateServos();
}
