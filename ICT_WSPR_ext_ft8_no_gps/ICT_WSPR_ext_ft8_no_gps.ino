/*
   HABalloon by KD2NDR, Miami Florida October 25 2018
   Improvements by YO3ICT, Romania, April-May 2019 
   Improvements By SA6BSS, Sweden, 2020-2026
   Changes by SQ9GOL, Poland, 2026: real VCC telemetry, fresh GPS time sync, GPS cold-start
   watchdog, CW on the tracker band, Traquito extended telemetry (see sq9gol-changes.diff)
   You may use and modify the following code to suit
   your needs so long as it remains open source
   and it is for non-commercial use only.
   Extended telemetry taken fromm SQ9GOL 2.3.4 firmware version
*/


#include <avr/wdt.h>
#include <TimeLib.h>
#include <TinyGPS++.h>
#include <JTEncode.h>
#include <avr/pgmspace.h>
#include <avr/power.h>
#include <avr/eeprom.h>
#include "ExtTelem.h"            // SQ9GOL: Traquito extended telemetry (User-Defined)
#include "FT8.h"                 // FT8 encoder (one "CQ call grid" transmission after the start-up CW)

// Set frequncy will be about 3hz lower when in flight at cold altitude
//#define WSPR_FREQ     3570185UL  // <<<<< SET TX FREQUENCY HERE
//#define WSPR_FREQ     7040185UL  // <<<<< SET TX FREQUENCY HERE
//#define WSPR_FREQ     10140285UL // <<<<< SET TX FREQUENCY HERE
//#define WSPR_FREQ     14097190UL // <<<<< SET TX FREQUENCY HERE
//#define WSPR_FREQ     18106200UL // <<<<< SET TX FREQUENCY HERE
//#define WSPR_FREQ     21096190UL // <<<<< SET TX FREQUENCY HERE  
#define WSPR_FREQ     24926055UL // <<<<< SET TX FREQUENCY HERE       
//#define WSPR_FREQ     28126100UL // <<<<< SET TX FREQUENCY HERE
#define ISM_WSPR_FREQ   13555425UL // = 1,500Hz audio on 13.553.900 Mhz // 13555425UL New correct ism freq
// FT8 dial frequency + 1500 Hz (lowest tone). One transmission only, after the start-up CW, see Timing.h
//#define FT8_FREQ      3574500UL  // 80 m
//#define FT8_FREQ      7075500UL  // 40 m
//#define FT8_FREQ      10137500UL // 30 m
//#define FT8_FREQ      14075500UL // 20 m
//#define FT8_FREQ      18101500UL // 17 m
//#define FT8_FREQ      21075500UL // 15 m
#define FT8_FREQ        24916500UL // 12 m  <<<<< SET FT8 FREQUENCY HERE (same band as WSPR_FREQ)
#define WSPR_CTC        1332       // WSPR CTC - 5332@8Mhz // 2666@4Mhz // 1332@2Mhz // 666@1Mhz

// Enumerations
TinyGPSPlus gps;
JTEncode jtencode;

// Global variables
unsigned long freq;
const char call[] = "SA7BSS";       // WSPR Standard callsign -- SA7BSS for bench testing, SA6BSS for flight
char tlm_channel1 = '1';            // Telemetry channel: 0/1/Q
char tlm_channel2 = '1';            // Telemetry channel: 0-9
const int32_t  TCXO_CORR_HZ = 0;    // SQ9GOL: TCXO correction in Hz (measured on the ground from WSPR reports); 0 = no correction
const uint32_t tcxo  = 26000000UL + TCXO_CORR_HZ; // TCXO/crystal frequency in Hz
const int8_t   TEMP_OFFSET_C = -21; // SQ9GOL: correction for the processor's temperature sensor (measured on the ground); 0 = no correction
const uint16_t BANDGAP_MV = 1135;   // SQ9GOL: 1.1 V reference voltage of this particular unit (1000-1200); calibrates the supply voltage measurement
const uint16_t MIN_TX_MV = 0;       // SQ9GOL: do not transmit below this voltage [mV], e.g. 2900; 0 = disabled (default)
const bool     CW_AT_START = true;  // SQ9GOL: CW with callsign at power-on (false = no CW, saves power at dawn)
const bool use180deg = false;       // Hardware config: true = 180° dipole (CLK0+CLK1), false = standard/ground-wire (CLK0)
const bool     FT8_AT_START = true; // one ~13 s FT8 "DE <FT8_CALL> <locator from GPS>" after the start-up CW, once the GPS has time and a fix (false = off)
const uint8_t  FT8_EVERY_SEQ = 3;   // FT8 once every N WSPR sequences (10 min each), in the idle minutes of the cycle: 1 = every sequence, 3 = every 30 min, 0 = only the one at start-up
const uint8_t  FT8_TOKEN = 0;       // 0 = "DE SA6BSS grid" (beacon, nobody calls back), 2 = "CQ SA6BSS grid"
const char FT8_CALL[] = "SA6BSS";   // FT8 callsign (upper case)
const uint16_t FT8_TX_DELAY_MS = 300; // FT8 starts this long after the 15 s boundary (WSJT-X itself starts 0.5 s late); adjust from the DT in the reports
// GPS lost (no fix update for FT8_JAM_AFTER_MS, e.g. jamming): FT8 "DE call grid" sweep every 10 min. FT8_JAM_TRIES transmissions, each one a bit
// later against the 15 s grid so that one of them lands inside a decoder's time window even though the clock is no longer GPS-synced.
const bool          FT8_JAM_ENABLE   = true;
const char          FT8_HOME_GRID[]  = "JO68";      // used when there has never been a fix since power-up (otherwise the last known grid)
const unsigned long FT8_JAM_AFTER_MS = 1200000UL;   // 20 min without a fix update
const uint8_t       FT8_JAM_TRIES    = 4;
const uint8_t       FT8_JAM_GAP_SYM  = 34;          // silence between tries in symbols (0.16 s): (79+34) x 0.16 s = 18.08 s start to start = +3.08 s per try
const uint8_t       FT8_JAM_EVERY_MIN = 10;         // repeat interval when there has never been a fix (with a fix history it follows the 10 min WSPR cycle)
const char CW[] = "SA6BSS";         // CW call at startup (SQ9GOL: character array instead of int - kanal.py fills in the callsign)
// ↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑↑  // Edit above settings to match your setup 
char call_telemetry[7];             // WSPR telemetry callsign
char loc_telemetry[5];              // WSPR telemetry locator
char TestGrid[5];                   // Testing grid for Geofence
uint8_t dbm, dbm_telemetry;         // Standard WSPR dbm - coarse altitude & WSPR telemetry dbm
char loc4[5];                       // 4 digit gridsquare locator
long lat, lon, oldlat, oldlon;      // Used for location
uint8_t tx_buffer[WSPR_SYMBOL_COUNT]; // WSPR Tx buffer (SQ9GOL 1.11.2026: 162 instead of 255 - not enough RAM for the stack, see TelemFunctions.h)
uint8_t symbol_count;               // JTencode
uint16_t tone_spacing, CTC;         // JTencode
int alt_meters = 0;
int telemetry_set = 0;
int Sats = 0;
int gps_speed = 0;
volatile bool proceed = false;
int w=1; 
bool Outside = true;              // Geofence flag
uint16_t vcc_mv = 0;              // SQ9GOL: measured supply voltage [mV]
unsigned long lastGpsReset = 0;   // SQ9GOL: millis() of the last GPS cold reset
bool gpsResetDone = false;
// SQ9GOL: data for extended telemetry (+4 min slot)
uint8_t mcusr_mirror __attribute__ ((section (".noinit")));   // MCUSR saved before clearing
uint8_t resetCause = 0;          // 0 power-on, 1 brown-out (BOD), 2 watchdog, 3 external reset
uint8_t resetCount = 0;          // boot counter (EEPROM address 0)
unsigned long bootFixMs = 0;     // millis() of the first fix after boot (0 = not yet)
uint16_t vccTxMin = 0xFFFF;      // lowest voltage during transmission since the last extended frame [mV]
int16_t vspeed_cms = 0;          // vertical speed [cm/s]
bool havePrev = false; long prevAlt = 0; unsigned long prevFixMs = 0; float prevLat = 0, prevLon = 0;
uint8_t spoofTimeFlag = 0, spoofPosFlag = 0;
const uint8_t EXT_HDR_SLOT = 2;  // slot number in the Traquito header: 2 = frame at +4 min from channel start
//GeoFence grids by Matt Downs - 2E1GYP // Airborne transmissions of this sort are not legal over North Korea and Yemen
const char NoTXGrids[] PROGMEM = {"PN31 PN41 PN20 PN30 PN40 PM29 PM39 PM28 PM38 LK16 LK15 LK14 LK13 LK23 LK24 LK25 LK26 LK36 LK35 LK34 LK33 LK44 LK45 LK46 LK47 LK48 LK58 LK57 LK56 LK55"};


#include "TelemFunctions.h"       // Various telemetry functions
#include "Beep.h"                 // beeps and CW
#include "Timing.h"               // Scheduling - it will tx on first 2 min slot after power on, running the nominal 10 min schedule

// Function Prototype
void wdt_init(void) __attribute__ ((naked, used, section(".init3")));
// Function Implementation
void wdt_init(void)
 {
  mcusr_mirror = MCUSR;  // SQ9GOL: keep the boot cause
  MCUSR = 0x00;  //Clear all reset flags
  WDTCSR |= (1 << WDCE) | (1 << WDE);
  WDTCSR = (1 << WDP3) | (1 << WDP0);
 }

void setup()
 {
  wdt_enable(WDTO_8S);

  // SQ9GOL: boot cause and boot counter in EEPROM
  // 1.11.2026: at power-on the processor often sets PORF and BORF at the same time (voltage rises slowly) - then it is a normal start
  if      (mcusr_mirror & _BV(PORF))  resetCause = 0;
  else if (mcusr_mirror & _BV(WDRF))  resetCause = 2;
  else if (mcusr_mirror & _BV(BORF))  resetCause = 1;
  else if (mcusr_mirror & _BV(EXTRF)) resetCause = 3;
  else                                resetCause = 0;
  resetCount = eeprom_read_byte((uint8_t *)0) + 1;
  eeprom_update_byte((uint8_t *)0, resetCount);

  clock_prescale_set(clock_div_2);
  //clock_prescale_set(clock_div_4);

  DDRD |= 0b11110100;   // pins 2, 4, 5, 6, 7 - 328 pins set as output 

  if (CW_AT_START) cw_send(CW);   // CW call at startup

  PORTC |= 0b00001111;  // 328 pre-load HIGH (enables pull-ups while still inputs) - gps_on
  DDRC  |= 0b00001111;  // then switch to outputs, they go HIGH immediately - gps_on 
  delay(1000);
  Serial.begin(9600);
  delay(2000);

  Serial.write("$PCAS04,1*18\r\n");      //GPS only ATGM336
  //Serial.write("$PCAS04,2*1B\r\n");    //BD only ATGM336
  //Serial.write("$PCAS04,3*1A\r\n");    //BS + GPS mode ATGM336
  //Serial.write("$PCAS04,7*1E\r\n");    //All modes ATGM336 
 }

ISR(TIMER1_COMPA_vect) // Interrupt to drive the TX timing
 {  proceed = true; }

void loop()
 {
  wdt_reset();
  // SQ9GOL 1.11.2026: Mike 2.2 removed wdt_reset() from this loop. After every transmission the GPS restarts (GPS+BeiDou,
  // lots of GSV sentences) and at 2 MHz the loop could fail to exit for > 8 s -> watchdog restart (bench test:
  // ResetCause = watchdog after the 2nd consecutive transmission, missing frames, clock jump). Now: wdt_reset() on every
  // character and at most 64 characters per pass, so that TXtiming() checks the time regularly.
  uint8_t nGps = 0;
  while ((Serial.available() > 0) && (nGps++ < 64))
  {
    wdt_reset();
    gps.encode(Serial.read());   // GPS related functions need to be in here to work with tinyGPS Plus library
  }
  syncTimeFromGPS();               // SQ9GOL: set the clock only from a fresh RMC sentence with a real date
  if (!bootFixMs && gps.location.isValid()) { bootFixMs = millis(); if (!bootFixMs) bootFixMs = 1; }  // SQ9GOL
  if (gps.location.isValid() && (timeStatus() != timeNotSet))
  {
    TXtiming();                    // Process timing
  }
  else if (FT8_JAM_ENABLE)
  {
    ft8JamNoFix();                 // no fix/time since power-up: FT8 sweep after FT8_JAM_AFTER_MS
  }
  }
