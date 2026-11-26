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

__attribute__((noinline)) void TXtiming() // Timing
{
  static int8_t lastHandledMinute = -1;   // minute we've already acted on
  static bool firstTx = true;             // true until the first transmission after power-up

  static bool ft8Pending = FT8_AT_START;  // one FT8 transmission after the start-up CW, before the WSPR schedule begins
  static uint32_t lastFt8Cycle = 0xFFFFFFFFUL;  // 10-minute cycle (UTC) in which FT8 was last sent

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

  // Periodic FT8 (FT8_EVERY_SEQ, 0 = off): once every FT8_EVERY_SEQ WSPR sequences (10-minute cycles counted in UTC from the GPS time,
  // not from millis()), in the idle minutes of the cycle (the even minutes that are not in TX_SLOTS, and the odd minute after them),
  // so no WSPR slot is lost. Needs at least one idle slot in TX_SLOTS.
  if (FT8_EVERY_SEQ && (timeStatus() == timeSet))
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