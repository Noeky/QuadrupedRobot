#pragma once
// Forward-obstacle avoidance with the HC-SR04 in ultrasonic.h.
#include <Preferences.h>
#include "ultrasonic.h"

constexpr int AVOID_DEFAULT_DISTANCE_CM=40;
constexpr int AVOID_MIN_DISTANCE_CM=5;
constexpr int AVOID_MAX_DISTANCE_CM=100;
constexpr char AVOID_PREFS_NAMESPACE[]="quad-avoid";
constexpr char AVOID_DISTANCE_KEY[]="dist-cm";
constexpr int AVOID_CLEAR_MARGIN_MM=50;
constexpr uint32_t AVOID_MAX_SAMPLE_AGE_MS=400;
constexpr uint32_t AVOID_SETTLE_MS=250;
constexpr uint32_t AVOID_RECHECK_MS=1000;
bool avoidEnabled=true;
int avoidDistanceCm=AVOID_DEFAULT_DISTANCE_CM;
int avoidDistanceMm=avoidDistanceCm*10;
float avoidTurnSign=1.f;        // +1 left, -1 right
uint32_t avoidTurnMs=2000;
float avoidTurnStrideMm=18.f;
uint8_t avoidMaxTurns=8;
uint8_t avoidTurns=0, avoidNearCount=0, avoidClearCount=0;
uint32_t avoidSampleSequence=0;
float avoidFirstTurnSign=1.f;

enum AvoidPhase : uint8_t {
  AVOID_IDLE=0, AVOID_STAND, AVOID_TURN, AVOID_RECHECK, AVOID_HOLD
};
AvoidPhase avoidPhase=AVOID_IDLE;
uint32_t avoidPhaseAt=0;

void loadAvoidDistance() {
  Preferences prefs;
  unsigned cm=AVOID_DEFAULT_DISTANCE_CM;
  if (prefs.begin(AVOID_PREFS_NAMESPACE,true)) {
    cm=prefs.getUInt(AVOID_DISTANCE_KEY,AVOID_DEFAULT_DISTANCE_CM);
    prefs.end();
  }
  avoidDistanceCm=cm>=AVOID_MIN_DISTANCE_CM && cm<=AVOID_MAX_DISTANCE_CM
    ? int(cm) : AVOID_DEFAULT_DISTANCE_CM;
  avoidDistanceMm=avoidDistanceCm*10;
}

const char *avoidPhaseName() {
  switch (avoidPhase) {
    case AVOID_IDLE: return "idle";
    case AVOID_STAND: return "standing";
    case AVOID_TURN: return "turning";
    case AVOID_RECHECK: return "recheck";
    case AVOID_HOLD: return "hold";
  }
  return "?";
}

void avoidReset() {
  avoidPhase=AVOID_IDLE;
  avoidTurns=0;
  avoidNearCount=0;
  avoidClearCount=0;
  avoidSampleSequence=usRead().sequence;
}

void avoidNextTurn() {
  if (avoidTurns>=avoidMaxTurns) {
    avoidPhase=AVOID_HOLD;
    reply("Avoid: no confirmed clearance; holding.",false);
    return;
  }
  // Try the preferred side once, then sweep back and across to the other side.
  const float sign=avoidTurns==0 ? avoidFirstTurnSign : -avoidFirstTurnSign;
  startTurnInPlace(sign,avoidTurnMs,avoidTurnStrideMm);
  avoidPhase=turning ? AVOID_TURN : AVOID_HOLD;
  if (turning) ++avoidTurns;
}

void avoidTick() {
  if (!avoidEnabled || avoidPhase==AVOID_HOLD) return;
  const UsReading sample=usRead();
  const uint32_t now=millis();
  const bool fresh=sample.sequence!=0 && now-sample.stampMs<=AVOID_MAX_SAMPLE_AGE_MS;
  if (avoidPhase==AVOID_IDLE) {
    if (!walking || walkDirection<=0.f || walkDirectionTarget<=0.f) {
      avoidNearCount=0;
      avoidSampleSequence=sample.sequence;
      return;
    }
    if (fresh && sample.sequence==avoidSampleSequence) return;
    if (sample.sequence-avoidSampleSequence!=1) avoidNearCount=0;
    avoidSampleSequence=sample.sequence;
    if (fresh) {
      const bool near=sample.rawMm>=0 && sample.rawMm<=avoidDistanceMm;
      avoidNearCount=near ? avoidNearCount+1 : 0;
      if (avoidNearCount<2) return;
    }
    stopWalk();
    float target[SERVO_COUNT];
    if (buildStandTarget(target)) beginTransition(target);
    avoidFirstTurnSign=avoidTurnSign;
    avoidPhase=fresh && transitioning ? AVOID_STAND : AVOID_HOLD;
    reply(fresh ? "Avoid: obstacle ahead; stopped." : "Avoid: ultrasonic samples stale; stopped.",fresh);
    return;
  }
  if (avoidPhase==AVOID_STAND) {
    if (!transitioning && fresh) avoidNextTurn();
    else if (!transitioning) {
      avoidPhase=AVOID_HOLD;
      reply("Avoid: ultrasonic samples stale; holding.",false);
    }
    return;
  }
  if (avoidPhase==AVOID_TURN) {
    if (!turning && !transitioning) {
      avoidPhase=AVOID_RECHECK;
      avoidPhaseAt=now;
      avoidSampleSequence=sample.sequence;
      avoidClearCount=0;
    }
    return;
  }
  if (!fresh) {
    avoidPhase=AVOID_HOLD;
    reply("Avoid: ultrasonic samples stale; holding.",false);
    return;
  }
  if (sample.sequence!=avoidSampleSequence &&
      int32_t(sample.stampMs-avoidPhaseAt)>=int32_t(AVOID_SETTLE_MS)) {
    if (sample.sequence-avoidSampleSequence!=1) avoidClearCount=0;
    avoidSampleSequence=sample.sequence;
    const bool clear=sample.rawMm>avoidDistanceMm+AVOID_CLEAR_MARGIN_MM;
    avoidClearCount=clear ? avoidClearCount+1 : 0;
    if (avoidClearCount>=3) {
      startWalk(1.f,0.f);
      if (walking) {
        avoidReset();
        reply("Avoid: clearance confirmed; resuming forward.");
      } else {
        avoidPhase=AVOID_HOLD;
      }
      return;
    }
  }
  if (now-avoidPhaseAt>=AVOID_RECHECK_MS) avoidNextTurn();
}

void avoidStatus() {
  Serial.printf("avoid=%d phase=%s dist=%d cm us=%d mm turns=%u/%u turn=%s ms=%lu stride=%.1f\n",
                avoidEnabled, avoidPhaseName(), avoidDistanceCm, usRead().filteredMm,
                avoidTurns, avoidMaxTurns, avoidTurnSign>0 ? "left" : "right",
                (unsigned long)avoidTurnMs, avoidTurnStrideMm);
}

bool avoidCommand(const String &cmd) {
  if (cmd=="turn left" || cmd.startsWith("turn left ") ||
      cmd=="turn right" || cmd.startsWith("turn right ")) {
    const bool left=cmd.startsWith("turn left");
    float ms=float(avoidTurnMs);
    char tail;
    if ((cmd!="turn left" && cmd!="turn right" &&
         sscanf(cmd.c_str(), left ? "turn left %f %c" : "turn right %f %c", &ms, &tail)!=1) ||
        !isfinite(ms) || ms<300.f || ms>8000.f) {
      reply("Use turn left|right [300..8000 ms].",false); return true;
    }
    startTurnInPlace(left ? 1.f : -1.f, uint32_t(ms+0.5f), avoidTurnStrideMm);
    if (commandOK) avoidReset();
    return true;
  }
  if (cmd=="avoid on") {
    if (!avoidEnabled) avoidReset();
    avoidEnabled=true;
    reply("Avoid on: stop at "+String(avoidDistanceCm)+" cm; turn and verify clearance.");
    return true;
  }
  if (cmd=="avoid off") {
    const bool scanning=avoidPhase==AVOID_STAND || avoidPhase==AVOID_TURN || avoidPhase==AVOID_RECHECK;
    if (scanning) stopWalk();
    avoidEnabled=false; avoidReset();
    reply(scanning ? "Avoid off; scan stopped." : "Avoid off.");
    return true;
  }
  if (cmd=="avoid" || cmd=="avoid status") {
    avoidStatus();
    reply("Avoid status printed.");
    return true;
  }
  if (cmd.startsWith("avoid dist ")) {
    float cm; char tail;
    if (sscanf(cmd.c_str(),"avoid dist %f %c",&cm,&tail)!=1 ||
        !isfinite(cm) || cm<AVOID_MIN_DISTANCE_CM || cm>AVOID_MAX_DISTANCE_CM) {
      reply("Use avoid dist CM (5..100).",false); return true;
    }
    const unsigned distance=unsigned(cm+0.5f);
    Preferences prefs;
    if (!prefs.begin(AVOID_PREFS_NAMESPACE,false)) {
      reply("Could not open avoid settings.",false); return true;
    }
    const bool saved=prefs.getUInt(AVOID_DISTANCE_KEY,0)==distance ||
      prefs.putUInt(AVOID_DISTANCE_KEY,distance)==sizeof(distance);
    prefs.end();
    if (!saved) {
      reply("Could not save avoid threshold.",false); return true;
    }
    if (avoidDistanceCm!=int(distance)) {
      avoidNearCount=0;
      avoidClearCount=0;
    }
    avoidDistanceCm=int(distance);
    avoidDistanceMm=avoidDistanceCm*10;
    reply("Avoid threshold saved: "+String(avoidDistanceCm)+" cm ("+String(avoidDistanceMm)+" mm).");
    return true;
  }
  if (cmd=="avoid turn left" || cmd=="avoid turn right") {
    avoidTurnSign=(cmd=="avoid turn left") ? 1.f : -1.f;
    reply(String("Avoid turn: ")+(avoidTurnSign>0 ? "left" : "right")+".");
    return true;
  }
  if (cmd.startsWith("avoid turnms ")) {
    long ms; char tail;
    if (sscanf(cmd.c_str(),"avoid turnms %ld %c",&ms,&tail)!=1 || ms<300 || ms>8000) {
      reply("Use avoid turnms 300..8000.",false); return true;
    }
    avoidTurnMs=uint32_t(ms);
    reply("Avoid turn duration: "+String(ms)+" ms (gait part; stand transitions add ~3 s).");
    return true;
  }
  if (cmd.startsWith("avoid stride ")) {
    float mm; char tail;
    if (sscanf(cmd.c_str(),"avoid stride %f %c",&mm,&tail)!=1 ||
        !isfinite(mm) || mm<TURN_STRIDE_MIN || mm>TURN_STRIDE_MAX) {
      reply("Use avoid stride 5..30 mm.",false); return true;
    }
    avoidTurnStrideMm=mm;
    reply("Avoid turn stride: "+String(mm,1)+" mm.");
    return true;
  }
  if (cmd.startsWith("avoid max ")) {
    long n; char tail;
    if (sscanf(cmd.c_str(),"avoid max %ld %c",&n,&tail)!=1 || n<1 || n>12) {
      reply("Use avoid max 1..12.",false); return true;
    }
    avoidMaxTurns=uint8_t(n);
    reply("Avoid max turns: "+String(n)+".");
    return true;
  }
  return false;
}
