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

void TXtiming() // Timing
{
  static int8_t lastHandledMinute = -1;   // minute we've already acted on
  static bool ft8Pending = FT8_AT_START;  // one FT8 transmission after the start-up CW, before the WSPR sequence begins
  static uint32_t lastJamCycle = 0xFFFFFFFFUL;  // 10-minute cycle in which the GPS-lost FT8 sweep was last sent

  // FT8 at start-up: first 15 s boundary (:00 :15 :30 :45) inside an ODD minute once the clock is set. WSPR slots start on even
  // minutes, and 12.6 s + GPS restart still finishes before the next even minute. Until it has been sent (or skipped) the WSPR
  // sequence waits, so at most a minute or two is lost at start-up.
  if (ft8Pending)
  {
    if ((timeStatus() == timeSet) && (minute() & 1) && ((second() % 15) == 0))
    {
      ft8Pending = false;
      ft8Send();
    }
    return;
  }

  // GPS lost for > FT8_JAM_AFTER_MS (the clock is free-running): once per 10-minute cycle, at the first WSPR pair boundary (even minute, no
  // pair in progress), FT8_JAM_TRIES FT8 transmissions in a row (about 85-100 s) instead of the standard frame of that pair - the WSPR pair
  // then starts at the next even minute, so one 2-minute slot is lost per sweep.
  if (FT8_JAM_ENABLE && (timeStatus() == timeSet) && gpsLost())
  {
    uint32_t cyc = now() / 600UL;
    if (((minute() & 1) == 0) && (telemetry_set == 0) && (second() <= 15) && (cyc != lastJamCycle))
    {
      lastJamCycle = cyc;
      ft8JamRound(true);
      return;
    }
  }

  if ((timeStatus() == timeSet) && (second() <= 1) && (minute() != lastHandledMinute))
  {
    lastHandledMinute = minute();
    setGPStime();

    if ((minute() % 2) == 0)              // any even minute = start of a WSPR slot
    {
      if (telemetry_set == 0)             // prepare data for the pair
      {
        loc4calc();
        call_telem();
        dbm_alt();
        loc_dbm_telem();
        telemetry_set = 1;
        geofence_check();
        freq = (Outside == true) ? WSPR_FREQ : ISM_WSPR_FREQ;
      }

      if (telemetry_set == 1)             // standard WSPR message, first slot
      {
        gps_off();
        rf_on();
        setModeWSPR();
        encode();
        telemetry_set = 2;
      }
      else if (telemetry_set == 2)        // telemetry message, next slot
      {
        setModeWSPR_telem();
        encode();
        rf_off();
        gps_on();
        telemetry_set = 0;
      if (w < 4) w++;
      if (w == 4) software_reset();
      }
    }
  }
}