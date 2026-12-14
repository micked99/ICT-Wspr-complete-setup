/*
   ExtTelem.h - SQ9GOL: extended telemetry in Traquito "Extended Telemetry / User-Defined" format
   (compatible with the WsprEncoded library by Douglas Malnati: https://github.com/traquito/WsprEncoded).
   No Arduino dependencies - the same file compiles on a PC for testing against the Traquito decoder.

   Fields (definition order = order in the description for the Traquito Dashboard):
     VccTx      1.8 .. 4.2 V, step 0.05   lowest supply voltage measured during transmission (10 min)
     Sats       0 .. 15, step 1           number of satellites (0 = no fresh fix)
     VSpeed    -4 .. 4 m/s, step 0.25     vertical speed from GPS altitude every 10 min
     BootFixMin 0 .. 30 min, step 1       minutes from power-on to first GPS fix (30 = 30 or more)
     Resets     0 .. 31, step 1           processor boot counter (EEPROM, modulo 32)
     ResetCause 0 .. 3                    cause of last boot: 0 power-on, 1 brown-out (BOD),
                                          2 watchdog, 3 external reset
     SpoofTime  0 .. 1                    GPS time jumped by > 3 s relative to the tracker clock (last 10 min)
     SpoofPos   0 .. 1                    position/altitude jumped unrealistically for a balloon (last 10 min)
   Header: HdrTelemetryType 0 (extended), HdrRESERVED 0, HdrType 0 (user-defined), HdrSlot = slot number 0-4
   (0 = standard frame, 1 = basic telemetry, 2 = +4 min, 3 = +6 min, 4 = +8 min).
*/
#pragma once
#include <stdint.h>

struct ExtTelemData {
  uint16_t vccTx_mV;
  uint8_t  sats;
  int16_t  vspeed_cms;     // cm/s
  uint8_t  bootFixMin;
  uint8_t  resets;
  uint8_t  resetCause;
  uint8_t  spoofTime;
  uint8_t  spoofPos;
};

static const uint8_t EXT_POWER_DBM[19] = {0, 3, 7, 10, 13, 17, 20, 23, 27, 30, 33, 37, 40, 43, 47, 50, 53, 57, 60};

static int32_t extClamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

// field value number = round((value - low) / step), value clamped to the range beforehand (as in WsprEncoded)
static uint32_t extFieldNum(int32_t value, int32_t low, int32_t high, int32_t step)
{
  value = extClamp(value, low, high);
  return (uint32_t)((value - low + step / 2) / step);
}

// encodes data into (callsign[7], grid4[5], dbm); id13 = 2 channel characters, hdrSlot = 0..4
#ifdef __AVR__
__attribute__((noinline))   // SQ9GOL v2.3.4: the nv/num arrays don't occupy stack during wspr_encode
#endif
static void extTelemEncode(const ExtTelemData &d, const char id13[2], uint8_t hdrSlot,
                           char callsign[7], char grid4[5], uint8_t &dbm)
{
  // user fields: values in integer units (mV, cm/s), number of values as in the definition
  const uint32_t nv[8]  = {49, 16, 33, 31, 32, 4, 2, 2};
  uint32_t num[8];
  num[0] = extFieldNum(d.vccTx_mV, 1800, 4200, 50);
  num[1] = extFieldNum(d.sats, 0, 15, 1);
  num[2] = extFieldNum(d.vspeed_cms, -400, 400, 25);
  num[3] = extFieldNum(d.bootFixMin, 0, 30, 1);
  num[4] = extFieldNum(d.resets % 32, 0, 31, 1);
  num[5] = extFieldNum(d.resetCause, 0, 3, 1);
  num[6] = extFieldNum(d.spoofTime ? 1 : 0, 0, 1, 1);
  num[7] = extFieldNum(d.spoofPos ? 1 : 0, 0, 1, 1);

  uint64_t v = 0;
  for (int8_t i = 7; i >= 0; --i) { v *= nv[i]; v += num[i]; }  // user fields, starting from the last
  v *= 5;  v += hdrSlot;                                        // HdrSlot
  v *= 16; v += 0;                                              // HdrType = user-defined
  v *= 4;  v += 0;                                              // HdrRESERVED
  v *= 2;  v += 0;                                              // HdrTelemetryType = extended

  dbm = EXT_POWER_DBM[v % 19]; v /= 19;
  uint8_t g4 = v % 10; v /= 10;
  uint8_t g3 = v % 10; v /= 10;
  uint8_t g2 = v % 18; v /= 18;
  uint8_t g1 = v % 18; v /= 18;
  grid4[0] = 'A' + g1; grid4[1] = 'A' + g2; grid4[2] = '0' + g3; grid4[3] = '0' + g4; grid4[4] = 0;
  uint8_t id6 = v % 26; v /= 26;
  uint8_t id5 = v % 26; v /= 26;
  uint8_t id4 = v % 26; v /= 26;
  uint8_t id2 = v % 36;
  callsign[0] = id13[0];
  callsign[1] = id2 < 10 ? '0' + id2 : 'A' + (id2 - 10);
  callsign[2] = id13[1];
  callsign[3] = 'A' + id4; callsign[4] = 'A' + id5; callsign[5] = 'A' + id6; callsign[6] = 0;
}
