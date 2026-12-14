// ---- Schedule setup (10-minute cycle, 2-minute slots at minutes 0, 2, 4, 6, 8) ----
#define SLOT(m) (1 << ((m) / 2))
const uint8_t TX_SLOTS  = SLOT(0) | SLOT(2) | SLOT(4) | SLOT(6);  // minutes that transmit; any other even minute is idle (GPS only)
const uint8_t TLM_SLOT  = 2;              // minute that carries the telemetry message (must be one of TX_SLOTS)
const bool    EXT_TELEM_ENABLED = false;  // true = extended telemetry in the +4 min slot, false = that slot repeats the standard frame instead
const uint8_t EXT_SLOT_OFFSET = 4;        // SQ9GOL: Traquito extended telemetry in the +4 min slot (instead of a frame repeat)
const uint8_t PREP_SLOT = 0;              // slot where new GPS data is used, if 8 is gps-on =0, if 6 is gps-on =8 (the first TX slot after the idle one)

// FT8: one "<DE|CQ> call grid" transmission (~13 s), the grid is the 4 character locator from the current GPS fix (loc4, same as WSPR).
// The GPS is off while transmitting, like WSPR.
__attribute__((noinline)) void ft8Send()
{
  loc4calc();
  geofence_check();                       // never transmit FT8 inside the no-TX grids
  bool lowV = false;
  if (MIN_TX_MV) { uint16_t v = readVccmV(); lowV = (v && v < MIN_TX_MV); }
  if (Outside && !lowV && ft8Encode(FT8_TOKEN, FT8_CALL, loc4, tx_buffer))
  {
    gps_off();
    rf_on();
    delay(FT8_TX_DELAY_MS);
    ft8_tx();
    rf_off();
    gps_on();
  }
}

// GPS lost: no fix update for FT8_JAM_AFTER_MS (also true when there has never been one, once the board has been up that long).
__attribute__((noinline)) bool gpsLost()
{
  return (millis() > FT8_JAM_AFTER_MS) && (gps.location.age() > FT8_JAM_AFTER_MS);
}

// GPS lost: FT8_JAM_TRIES FT8 transmissions, each start FT8_JAM_GAP_SYM symbols after the end of the previous one (+3.08 s against the 15 s grid
// per try). Grid = last known position, or FT8_HOME_GRID when there has never been a fix. waitBoundary: the clock was set once, so start on
// its next :00/:15/:30/:45; without any time at all it starts at once.
__attribute__((noinline)) void ft8JamRound(bool waitBoundary)
{
  if (gps.location.isValid()) loc4calc();
  else { for (uint8_t i = 0; i < 5; i++) loc4[i] = FT8_HOME_GRID[i]; }
  geofence_check();
  bool lowV = false;
  if (MIN_TX_MV) { uint16_t v = readVccmV(); lowV = (v && v < MIN_TX_MV); }
  if (!Outside || lowV || !ft8Encode(FT8_TOKEN, FT8_CALL, loc4, tx_buffer)) return;
  gps_off();
  rf_on();
  if (waitBoundary) { while ((second() % 15) != 0) wdt_reset(); }
  delay(FT8_TX_DELAY_MS);
  for (uint8_t k = 0; k < FT8_JAM_TRIES; k++) ft8_tx((k + 1 < FT8_JAM_TRIES) ? FT8_JAM_GAP_SYM : 0);
  rf_off();
  gps_on();
}

// Called from loop() when TXtiming() is not running (no fix or no time since power-up).
__attribute__((noinline)) void ft8JamNoFix()
{
  static unsigned long nextMs = 0;
  if (!gpsLost() || ((long)(millis() - nextMs) < 0)) return;
  ft8JamRound(timeStatus() == timeSet);
  nextMs = millis() + (unsigned long)FT8_JAM_EVERY_MIN * 60000UL;
}

__attribute__((noinline)) void TXtiming() // Timing
{
  static int8_t lastHandledMinute = -1;   // minute we've already acted on
  static bool firstTx = true;             // true until the first transmission after power-up

  static bool ft8Pending = FT8_AT_START;  // one FT8 transmission after the start-up CW, before the WSPR schedule begins
  static uint32_t lastFt8Cycle = 0xFFFFFFFFUL;  // 10-minute cycle (UTC) in which FT8 was last sent
  static uint32_t lastJamCycle = 0xFFFFFFFFUL;  // 10-minute cycle in which the GPS-lost FT8 sweep was last sent

  // FT8 at start-up: first 15 s boundary (:00 :15 :30 :45) inside an ODD minute once the clock is set. An odd minute is never a WSPR
  // slot, and 12.6 s + GPS restart still finishes before the next even minute. Until it has been sent (or skipped) the WSPR schedule
  // waits, so at most a minute or two is lost at start-up.
  if (ft8Pending)
  {
    if ((timeStatus() == timeSet) && (minute() & 1) && ((second() % 15) == 0))
    {
      ft8Pending = false;
      ft8Send();
      lastFt8Cycle = now() / 600UL;       // no second FT8 in the idle window of this same cycle
    }
    return;
  }

  // GPS lost for > FT8_JAM_AFTER_MS (the clock is free-running): once per 10-minute cycle, at the start of the idle even minute (the sweep takes
  // about 85 s of the 120 s idle window), FT8_JAM_TRIES FT8 transmissions in a row. This replaces the periodic FT8 below while the GPS is lost.
  bool jam = FT8_JAM_ENABLE && gpsLost();
  if (jam && (timeStatus() == timeSet))
  {
    uint8_t m10 = minute() % 10;
    uint32_t cyc = now() / 600UL;
    if (((m10 & 1) == 0) && !(TX_SLOTS & SLOT(m10)) && (second() <= 15) && (cyc != lastJamCycle))
    {
      lastJamCycle = cyc;
      ft8JamRound(true);
      return;
    }
  }

  // Periodic FT8 (FT8_EVERY_SEQ, 0 = off): once every FT8_EVERY_SEQ WSPR sequences (10-minute cycles counted in UTC from the GPS time,
  // not from millis()), in the idle minutes of the cycle (the even minutes that are not in TX_SLOTS, and the odd minute after them),
  // so no WSPR slot is lost. Needs at least one idle slot in TX_SLOTS.
  if (FT8_EVERY_SEQ && !jam && (timeStatus() == timeSet))
  {
    uint8_t evenMin = (minute() % 10) & ~1;
    bool idleWindow = !(TX_SLOTS & SLOT(evenMin));
    uint32_t cyc = now() / 600UL;
    if (idleWindow && ((second() % 15) == 0) && ((cyc % FT8_EVERY_SEQ) == 0) && (cyc != lastFt8Cycle))
    {
      lastFt8Cycle = cyc;
      ft8Send();
      return;
    }
  }

  if ((timeStatus() == timeSet) && (second() <= 1) && (minute() != lastHandledMinute))
  {
    lastHandledMinute = minute();

    uint8_t slot = minute() % 10;         // position in the 10-minute cycle

if (((slot % 2) == 0) && ((TX_SLOTS & SLOT(slot)) || firstTx))   // a TX slot, or the first even minute after power-up
    {
      if ((slot == PREP_SLOT) || (telemetry_set == 0))  // fresh data at PREP_SLOT, or at first slot after power-up
      {
        loc4calc();
        call_telem();
        dbm_alt();
        loc_dbm_telem();
        geofence_check();
        freq = (Outside == true) ? WSPR_FREQ : ISM_WSPR_FREQ;
        telemetry_set = 1;                // data is ready
        gpsWatchdog();                    // SQ9GOL: GPS cold start when the fix hasn't refreshed for > 20 min
        prepMotion();                     // SQ9GOL: vertical speed, position jumps
      }

      if (MIN_TX_MV && telemetry_set && vcc_mv && vcc_mv < MIN_TX_MV) { firstTx = false; return; }  // SQ9GOL: voltage too low - skip slot, GPS stays on

      gps_off();
      rf_on();
      if ((slot == TLM_SLOT) && !firstTx) setModeWSPR_telem();
      else if (EXT_TELEM_ENABLED && (slot == (PREP_SLOT + EXT_SLOT_OFFSET) % 10) && !firstTx) setModeWSPR_ext();   // SQ9GOL
      else                                setModeWSPR();
      encode();
      rf_off();
      gps_on();
      firstTx = false;
    }
    // idle slot: nothing to do, the GPS is already on after the previous TX
  }
}