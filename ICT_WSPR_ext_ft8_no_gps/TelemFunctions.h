/*
   Telemetry functions


 SQ9GOL 1.11.2026 (v2.3.4): __attribute__((noinline)) on the data-preparation functions and setModeWSPR*.
 With -flto the compiler inlines them into main(), and main() reserves 467 B of stack for all their variables at once -
 those bytes are also occupied during JTEncode::wspr_encode (349 B). Separate functions release the stack on return.

 SQ9GOL: the clock is set only from a time the GPS has just sent in an RMC sentence with a real date.
 TinyGPS++ stores an empty time field as 00:00:00, while the old time stays "valid" - hence the earlier minute jumps.
*/
__attribute__((noinline)) void syncTimeFromGPS()
 {
  if (gps.date.isUpdated() && gps.time.isUpdated())
 {
    uint16_t y = gps.date.year(); uint8_t mo = gps.date.month(), d = gps.date.day();
    uint8_t h = gps.time.hour(), mi = gps.time.minute(), s = gps.time.second();
    // v2.3.4: after power-on (without a fix) the GPS reports the default date 06.01.80 - TinyGPS++ turns it into the year 2080, and the old condition
    // y >= 2024 let it through (simulator: tracker clock set to 00:00:00 -> transmitting at the wrong time).
    // Now the year must be 2024-2079 and only together with a fresh position fix (the position is stored only with status A).
    if ((y >= 2024) && (y < 2080) && (gps.time.age() < 500) && gps.location.isValid() && (gps.location.age() < 1500))
 {
      if (timeStatus() != timeNotSet)        // SQ9GOL: GPS time differs from the tracker clock by > 3 s -> suspected GPS substitution (spoofing)
   {
        tmElements_t tm; tm.Second = s; tm.Minute = mi; tm.Hour = h; tm.Day = d; tm.Month = mo; tm.Year = CalendarYrToTm(y);
        long diff = (long)(makeTime(tm) - now());
        // 1.11.2026: after a cold start the GPS reports GPS time (UTC + 18 s), and after downloading the leap-second correction
        // it jumps to UTC - a 17-19 s jump is not GPS substitution (bench test: SpoofTime=1 right after power-on)
        long ad = diff < 0 ? -diff : diff;
        if (ad > 3 && (ad < 17 || ad > 19)) spoofTimeFlag = 1;
   }
      setTime(h, mi, s, d, mo, y);
 }
 }
 }

void setGPStime() { syncTimeFromGPS(); }   // compatibility with old code

// SQ9GOL: supply voltage (the cells power the processor directly) - measures the 1.1 V reference against AVcc
uint16_t readVccmV()
 {
  ADMUX = _BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1);
  ADCSRA |= _BV(ADEN);
  delay(10);
  ADCSRA |= _BV(ADSC); while (bit_is_set(ADCSRA, ADSC));   // first reading discarded
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 8; i++) { ADCSRA |= _BV(ADSC); while (bit_is_set(ADCSRA, ADSC)); sum += ADCW; }
  ADCSRA &= ~_BV(ADEN);
  if (sum == 0) return 0;
  return (uint16_t)((uint32_t)BANDGAP_MV * 1023UL * 8UL / sum);
 }

// SQ9GOL: GPS with no new fix for > 20 min (e.g. after signal substitution) -> cold start of the ATGM336 module, at most every 30 min
__attribute__((noinline)) void gpsWatchdog()
 {
  unsigned long now = millis();
  if (gps.location.age() > 1200000UL && (!gpsResetDone || now - lastGpsReset > 1800000UL))
 {
    Serial.write("$PCAS10,2*1E\r\n");   // cold start
    delay(50);
    lastGpsReset = now; gpsResetDone = true;
 }
 }

__attribute__((noinline)) void loc4calc() // Determine the locator from the GPS data
 {
  lon = (gps.location.lng() * 100000) + 18000000L;
  lat = (gps.location.lat() * 100000) +  9000000L;
  loc4[0] = 'A' + lon / 2000000;
  loc4[1] = 'A' + lat / 1000000;
  loc4[2] = '0' + (lon % 2000000) / 200000;
  loc4[3] = '0' + (lat % 1000000) / 100000;
  loc4[4] = '\0';
 }

__attribute__((noinline)) void call_telem() // Determine the telemetry callsign
 {
  alt_meters = gps.altitude.meters();
  char MH[2] = {'A', 'A'};
  MH[0] += ((lon % 200000) / 8333);
  MH[1] += ((lat % 100000) / 4166);
  call_telemetry[0] = tlm_channel1;
  call_telemetry[2] = tlm_channel2;
  int a = MH[0] - 'A';
  int b = MH[1] - 'A';
  int c = a * 24 + b;
  int d = int(alt_meters / 20);
  long e = (long)(1068L * c + d);
  long f = float(e / 17576L);
  if (f < 10)
  call_telemetry[1] = f + '0';
  else
  call_telemetry[1] = f - 10 + 'A';
  long g = e - f * 17576L;
  int h = int(g / 676);
  call_telemetry[3] = h + 'A';
  long i = g - h * 676L;
  int j = int(i / 26);
  call_telemetry[4] = j + 'A';
  long k = i - j * 26L;
  int l = int(k / 1);
  call_telemetry[5] = l + 'A';
 }

__attribute__((noinline)) void loc_dbm_telem() // Determine the locator and dBm value for the telemetry transmission
 {
  Sats = gps.satellites.value();
  gps_speed = gps.speed.knots();
  int wADC = 0;
  int temp = 0;
  float volt = 0;
  int sensorVolt = 0;
  ADMUX = (_BV(REFS1) | _BV(REFS0) | _BV(MUX3));
  ADCSRA |= _BV(ADEN);
  delay(20);
  for (int i=0;i<5;i++)
 {
  ADCSRA |= _BV(ADSC);
  while (bit_is_set(ADCSRA, ADSC));
  wADC = wADC + ADCW;
  delay(20);
 }
  wADC = wADC / 5;
  temp = (wADC - 305.11 ) / 1.15 + TEMP_OFFSET_C;
  ADCSRA &= ~_BV(ADEN);           // SQ9GOL: ADC switched off after measurement
  delay(20);
 // analogReference(INTERNAL);     // mark out for fixed voltage
  for (int i=0;i<5;i++)
 {
 // sensorVolt = sensorVolt + analogRead(0); //analogRead(0) for the old boards // mark out for fixed voltage
 }
 // sensorVolt = sensorVolt / 5;   // mark out for fixed voltage
 // volt = sensorVolt * 1.1f;      // mark out for fixed voltage
 // volt = volt / 1023.0f;         // mark out for fixed voltage
 // volt = volt * 4.18f;           // mark out for fixed voltage
  vcc_mv = readVccmV();            // SQ9GOL: true supply voltage (under GPS load)
  volt = vcc_mv / 1000.0;
  if (volt < 3.0) volt = 3.0;      // mark out for fixed voltage
  if (volt > 4.95) volt = 4.95;    // mark out for fixed voltage
  if (temp < -49) temp = -49;
  if (temp > 39) temp = 39;
  // SQ9GOL: two lowest bits as in Traquito/U4B basic: "gpsValid" (fix fresher than 15 min)
  // and constant 1 = "this is basic telemetry" (in Mike's version: satellites >= 5; with 0, Traquito took the frame for extended)
  int GPS = (gps.location.age() < 900000UL) ? 1 : 0;
  oldlon = lon;
  oldlat = lat;
  Sats = 1;
  int temp_raw = (int)(1024L * (temp * 0.01 + 2.73)) / 5;
  temp_raw = (int)(temp_raw - 457) / 2;
  float batt_raw = (int)(1024L * volt) / 5;
  batt_raw = (batt_raw - 614) / 10;
  float round_number = round(batt_raw);
  if (round_number > batt_raw) round_number = round_number - 1;
  batt_raw = (int)round_number;
  long x = (temp_raw * 40L ) + batt_raw;
  long y = (x * 42L) + (int)gps_speed / 2;
  long z = (y * 2L) + (int)GPS;
  long xy = (z * 2L) + (int)Sats;
  long a = (int)(xy / 34200L);
  loc_telemetry[0] = a + 'A';
  long b = xy - (34200L * a);
  long c = (int)(b / 1900L);
  loc_telemetry[1] = c + 'A';
  long d = b - (1900L * c);
  long e = (int)(d / 190L);
  loc_telemetry[2] = e + '0';
  long f = d - (190L * e);
  long g = (int) (f / 19L);
  loc_telemetry[3] = g + '0';
  dbm_telemetry = f - (g * 19L);
  if (dbm_telemetry == 0) dbm_telemetry = 0;
  else if (dbm_telemetry == 1) dbm_telemetry = 3;
  else if (dbm_telemetry == 2) dbm_telemetry = 7;
  else if (dbm_telemetry == 3) dbm_telemetry = 10;
  else if (dbm_telemetry == 4) dbm_telemetry = 13;
  else if (dbm_telemetry == 5) dbm_telemetry = 17;
  else if (dbm_telemetry == 6) dbm_telemetry = 20;
  else if (dbm_telemetry == 7) dbm_telemetry = 23;
  else if (dbm_telemetry == 8) dbm_telemetry = 27;
  else if (dbm_telemetry == 9) dbm_telemetry = 30;
  else if (dbm_telemetry == 10) dbm_telemetry = 33;
  else if (dbm_telemetry == 11) dbm_telemetry = 37;
  else if (dbm_telemetry == 12) dbm_telemetry = 40;
  else if (dbm_telemetry == 13) dbm_telemetry = 43;
  else if (dbm_telemetry == 14) dbm_telemetry = 47;
  else if (dbm_telemetry == 15) dbm_telemetry = 50;
  else if (dbm_telemetry == 16) dbm_telemetry = 53;
  else if (dbm_telemetry == 17) dbm_telemetry = 57;
  else if (dbm_telemetry == 18) dbm_telemetry = 60;
 }
 
 #define WSPR_TONE_SPACING  146     // ~1.46 Hz

__attribute__((noinline)) void geofence_check()
 {
  Outside = true;
  for (unsigned int GridLoop = 0; GridLoop < sizeof(NoTXGrids); GridLoop = GridLoop + 5)
 {
  for (int CharLoop = 0; CharLoop < 4; CharLoop++)
 {
      TestGrid[CharLoop] = pgm_read_byte_near (NoTXGrids + CharLoop + GridLoop);
 }
  if ((loc4[0] == TestGrid[0]) && (loc4[1] == TestGrid[1]) && (loc4[2] == TestGrid[2]) && (loc4[3] == TestGrid[3])) {
      Outside = false;
      break;
 }
 }
 }

__attribute__((noinline)) void dbm_alt() // Coarse altitude for WSPR standard message dBm value
 {
  alt_meters = gps.altitude.meters();
  if (alt_meters >= 15000) dbm = 0;
  else if (alt_meters >= 14600) dbm = 3;
  else if (alt_meters >= 14200) dbm = 7;
  else if (alt_meters >= 13800) dbm = 10;
  else if (alt_meters >= 13400) dbm = 13;
  else if (alt_meters >= 13000) dbm = 17;
  else if (alt_meters >= 12600) dbm = 20;
  else if (alt_meters >= 12200) dbm = 23;
  else if (alt_meters >= 11800) dbm = 27;
  else if (alt_meters >= 11400) dbm = 30;
  else if (alt_meters >= 11000) dbm = 33;
  else if (alt_meters >= 10600) dbm = 37;
  else if (alt_meters >= 10200) dbm = 40;
  else if (alt_meters >= 9800) dbm = 43;
  else if (alt_meters >= 8000) dbm = 47;
  else if (alt_meters >= 6000) dbm = 50;
  else if (alt_meters >= 3000) dbm = 53;
  else if (alt_meters >= 1000) dbm = 57;
  else dbm = 60;
 }
 
__attribute__((noinline)) void setModeWSPR()
 {
  symbol_count = WSPR_SYMBOL_COUNT;
  tone_spacing = WSPR_TONE_SPACING;
  CTC = WSPR_CTC;
  memset(tx_buffer, 0, sizeof(tx_buffer));
  jtencode.wspr_encode(call, loc4, dbm, tx_buffer);
 }

__attribute__((noinline)) void setModeWSPR_telem()
 {
  symbol_count = WSPR_SYMBOL_COUNT;
  tone_spacing = WSPR_TONE_SPACING;
  CTC = WSPR_CTC;
  memset(tx_buffer, 0, sizeof(tx_buffer));
  jtencode.wspr_encode(call_telemetry, loc_telemetry, dbm_telemetry, tx_buffer);
 }

// SQ9GOL: vertical speed and unrealistic position/altitude jumps, computed at every new position (channel start slot)
__attribute__((noinline)) void prepMotion()
 {
  if (gps.location.age() > 300000UL) return;             // no fresh fix - nothing to compare
  unsigned long nowMs = millis();
  float la = gps.location.lat(), lo = gps.location.lng();
  long alt = gps.altitude.meters();
  if (havePrev)
 {
    float dt = (nowMs - prevFixMs) / 1000.0;
    if (dt > 60 && dt < 1800)
   {
      long vs = (long)((alt - prevAlt) * 100.0 / dt);
      vspeed_cms = (vs > 400) ? 400 : ((vs < -400) ? -400 : vs);
      float dy = (la - prevLat) * 111.2, dx = (lo - prevLon) * 111.2 * cos(la * 0.0174533);
      float km = sqrt(dx * dx + dy * dy);
      if (km > 400.0 * dt / 3600.0 + 50.0) spoofPosFlag = 1;            // > 400 km/h - not possible for a balloon
      if ((alt - prevAlt) > 3000 || (prevAlt - alt) > 3000) spoofPosFlag = 1;
   }
    else vspeed_cms = 0;
 }
  prevLat = la; prevLon = lo; prevAlt = alt; prevFixMs = nowMs; havePrev = true;
 }

__attribute__((noinline)) void setModeWSPR_ext()
 {
  ExtTelemData d;
  d.vccTx_mV   = (vccTxMin != 0xFFFF) ? vccTxMin : vcc_mv;
  d.sats       = (gps.location.age() < 900000UL) ? (uint8_t)min((uint32_t)15, gps.satellites.value()) : 0;
  d.vspeed_cms = vspeed_cms;
  d.bootFixMin = bootFixMs ? (uint8_t)min(30UL, bootFixMs / 60000UL) : 30;
  d.resets     = resetCount;
  d.resetCause = resetCause;
  d.spoofTime  = spoofTimeFlag;
  d.spoofPos   = spoofPosFlag;
  const char id13[2] = { tlm_channel1, tlm_channel2 };
  char c[7], g[5]; uint8_t p;
  extTelemEncode(d, id13, EXT_HDR_SLOT, c, g, p);
  symbol_count = WSPR_SYMBOL_COUNT;
  tone_spacing = WSPR_TONE_SPACING;
  CTC = WSPR_CTC;
  memset(tx_buffer, 0, sizeof(tx_buffer));
  jtencode.wspr_encode(c, g, p, tx_buffer);
  vccTxMin = 0xFFFF; spoofTimeFlag = 0; spoofPosFlag = 0;   // new measurement period
 }

// SQ9GOL 1.11.2026 (v2.3.4): writes to the Si5351 directly via the hardware TWI, without the Wire library.
// Reason: stack overflow. Wire holds 5 buffers of 32 B (160 B RAM), tx_buffer was 255 B, and the extended frame
// + JTEncode::wspr_encode (approx. 200 B of stack) + the Timer0 interrupt went about 110 B below the end of the variables
// (simavr simulator, bench test). The stack overwrote timer0_millis and the Serial object -> clock jumps (SpoofTime=1),
// and after millis() went backwards the loop in TimeLib's now() spun for > 8 s -> watchdog restart (stage 23, ResetCause 2).
// Settings as before with Wire but without Wire.begin(): TWBR = 0, prescaler 1 (SCL = F_CPU/16), no internal pull-ups.
// Every wait has a limit, so a hung I2C bus won't stall the program.
static bool twiWait()
 {
  uint16_t n = 0;
  while (!(TWCR & _BV(TWINT))) if (++n == 0) return false;   // approx. 0.2 s at 2 MHz
  return true;
 }

void Si5351a_Write_Reg (byte regist, byte value) {  // Writes "byte" into "regist" of Si5351a via I2C
  TWBR = 0; TWSR = 0;
  TWCR = _BV(TWINT) | _BV(TWSTA) | _BV(TWEN);                       // START
  if (twiWait() && ((TWSR & 0xF8) == 0x08 || (TWSR & 0xF8) == 0x10))
 {
    TWDR = 96 << 1; TWCR = _BV(TWINT) | _BV(TWEN);                  // address 0x60 + write
    if (twiWait() && (TWSR & 0xF8) == 0x18)
   {
      TWDR = regist; TWCR = _BV(TWINT) | _BV(TWEN);
      if (twiWait() && (TWSR & 0xF8) == 0x28)
     {
        TWDR = value; TWCR = _BV(TWINT) | _BV(TWEN);
        twiWait();
     }
   }
 }
  TWCR = _BV(TWINT) | _BV(TWSTO) | _BV(TWEN);                       // STOP
  uint16_t n = 0; while ((TWCR & _BV(TWSTO)) && ++n);
 }

void SetFrequency (uint32_t frequency) { // frequency is in centi-Hz (Hz x100); optimised for 14-28 MHz, no R divider

  uint64_t fvco;
  uint32_t outdivider;

  byte a;
  unsigned long b;
  float f;

  unsigned long MS0_P1;
  unsigned long MS1_P1;
  unsigned long MSNA_P1;
  unsigned long MSNA_P2;
  unsigned long MSNA_P3;

  // Target VCO ~850 MHz across 14-28 MHz band. "frequency" arrives in centi-Hz
  // (Hz x100), so the 850 MHz target is scaled to match (850,000,000 Hz x100).
  // Resulting outdivider range:
  // 14 MHz -> 60,  18 MHz -> 46,  21 MHz -> 40,  28 MHz -> 30
  // No R divider needed; outdivider always fits in phase reg (7 bits, max 127).
  outdivider = 85000000000ULL / frequency;

  // Must be even for correct 180 degree phase relationship
  if (outdivider % 2)
    outdivider--;

  // Sanity clamp — should never trigger in 14-28 MHz band
  if (outdivider < 4)   outdivider = 4;
  if (outdivider > 126) outdivider = 126;

  // VCO frequency, converted back down from centi-Hz to Hz to match tcxo/pll_c (which are in Hz).
  // This step is what preserves the ~1.4648 Hz WSPR tone spacing through to the PLL fractional
  // divider below — without it, tone steps collapse to whole Hz and WSPR decode breaks.
  fvco = (uint64_t)frequency * outdivider / 100;

  // -------------------------
  // CLK0 + CLK1 multisynth P1
  // -------------------------

  MS0_P1 = 128 * outdivider - 512;
  MS1_P1 = MS0_P1;

  // -------------------------
  // PLL (MSNA) calculation
  // -------------------------

  a = fvco / tcxo;

  f = fvco - a * tcxo;
  f = f * 924000UL;         // 924000UL;  "c" part of the XTAL->PLL feedback multiplier
  f = f / tcxo;
  b = f;

  f = 128.0 * b / 924000UL; // 924000UL; "c" part of the XTAL->PLL feedback multiplier
  MSNA_P1 = 128 * a + (unsigned long)f - 512;
  MSNA_P2 = 128 * b - (unsigned long)f * 924000UL; 
  MSNA_P3 = 924000UL; 

  // -------------------------
  // PLLA setup
  // -------------------------

  Si5351a_Write_Reg (26, (MSNA_P3 & 65280) >> 8);
  Si5351a_Write_Reg (27,  MSNA_P3 & 255);
  Si5351a_Write_Reg (28, (MSNA_P1 & 196608) >> 16);
  Si5351a_Write_Reg (29, (MSNA_P1 & 65280) >> 8);
  Si5351a_Write_Reg (30,  MSNA_P1 & 255);
  Si5351a_Write_Reg (31, ((MSNA_P3 & 983040) >> 12) | ((MSNA_P2 & 983040) >> 16));
  Si5351a_Write_Reg (32, (MSNA_P2 & 65280) >> 8);
  Si5351a_Write_Reg (33,  MSNA_P2 & 255);

  // -------------------------
  // CLK0 setup (no R divider — R bits in reg 44 left as 0)
  // -------------------------

  Si5351a_Write_Reg (16, 0x4F);  // Integer mode | PLLA | MS0, full drive (79 decimal)
  Si5351a_Write_Reg (42, 0);
  Si5351a_Write_Reg (43, 1);
  Si5351a_Write_Reg (44, (MS0_P1 & 196608) >> 16);
  Si5351a_Write_Reg (45, (MS0_P1 & 65280) >> 8);
  Si5351a_Write_Reg (46,  MS0_P1 & 255);
  Si5351a_Write_Reg (47, 0);
  Si5351a_Write_Reg (48, 0);
  Si5351a_Write_Reg (49, 0);

  // -------------------------
  // CLK1 setup — only when the 180° dipole hardware config is selected.
  // In standard/ground-wire mode CLK1 is left alone (it stays powered down,
  // as encode() disables it at the end of every transmission anyway).
  // -------------------------

  if (use180deg)
 {
    Si5351a_Write_Reg (17, 0x5F);  // Integer mode | PLLA | MS1 | CLK1_INV (SQ9GOL: inversion = exactly 180 deg on every band), full drive
    Si5351a_Write_Reg (50, 0);
    Si5351a_Write_Reg (51, 1);
    Si5351a_Write_Reg (52, (MS1_P1 & 196608) >> 16);
    Si5351a_Write_Reg (53, (MS1_P1 & 65280) >> 8);
    Si5351a_Write_Reg (54,  MS1_P1 & 255);
    Si5351a_Write_Reg (55, 0);
    Si5351a_Write_Reg (56, 0);
    Si5351a_Write_Reg (57, 0);

    // SQ9GOL 31.10.2026: 180 deg via inversion of the CLK1 output (CLK1_INV bit in reg. 17), as in Traquito.
    // The phase offset register counts in quarters of the VCO period: PHOFF = 2 * outdivider (Mike's version 2.2) gives 180 deg,
    // but fits in 7 bits only up to outdivider 63. Inversion gives exactly 180 deg on every band.
    Si5351a_Write_Reg (165, 0);                    // CLK0 phase offset = 0
    Si5351a_Write_Reg (166, 0);                    // CLK1 phase offset = 0 (CLK1_INV does the 180 deg)
 }

  // Reset PLLA to latch phase/frequency — required by Si5351 AN619
  Si5351a_Write_Reg (177, 32);
}

void encode()
{
  cli();

  TCCR1A = 0x00;
  TCNT1  = 0x00;

  TCCR1B = (1 << CS12) |
           (1 << CS10) |
           (1 << WGM12);

  TIMSK1 = (1 << OCIE1A);

  OCR1A = CTC;

  sei();

  uint8_t i;

  // Disable CLK2
  Si5351a_Write_Reg (18, 128);

  // CLK0 (and CLK1, if use180deg) enable is handled inside SetFrequency() on every call.

  for (i = 0; i < symbol_count; i++)
  {
    // freq is in Hz; tone_spacing = 146 = 1.46 Hz x100. Keeping this multiply in
    // centi-Hz all the way into SetFrequency() is what gives WSPR its correct
    // 1.4648 Hz tone step — do not collapse this to plain Hz before the call.
    SetFrequency((freq * 100UL) + (tx_buffer[i] * tone_spacing));

    proceed = false;

    if (i == 80) { uint16_t v = readVccmV(); if (v && v < vccTxMin) vccTxMin = v; }  // SQ9GOL: voltage during transmission

    while (!proceed);

    wdt_reset();
  }

  // Disable CLK0 and CLK1 outputs
  Si5351a_Write_Reg (16, 128);
  Si5351a_Write_Reg (17, 128);

  cli();

  TCCR1B = 0x00;

  sei();
}

// FT8: sends the 79 tones that are already in tx_buffer (ft8EncodeCQ). 8-FSK, 6.25 Hz spacing, 0.16 s per symbol.
// The symbol time is derived from WSPR_CTC (FT8 symbol = 15/64 of a WSPR symbol), so it follows whatever clock speed WSPR_CTC is set for.
// OCR1A alternates between two neighbouring values (error accumulator), so the average symbol time is exact.
// gapSym > 0: after the 79 tones stay silent for that many symbol times (0.16 s each) before returning (used between the GPS-lost retries).
__attribute__((noinline)) void ft8_tx(uint8_t gapSym = 0)
{
  uint32_t num = (uint32_t)(WSPR_CTC + 1) * 15UL;     // timer ticks per FT8 symbol = num / 64
  uint16_t q = num >> 6;
  uint8_t  r = num & 63, acc = 0;

  cli();
  TCCR1A = 0x00;
  TCNT1  = 0x00;
  TCCR1B = (1 << CS12) | (1 << CS10) | (1 << WGM12);
  TIMSK1 = (1 << OCIE1A);
  OCR1A  = q - 1;
  sei();

  Si5351a_Write_Reg (18, 128);                        // Disable CLK2

  for (uint8_t i = 0; i < 79; i++)
  {
    SetFrequency((FT8_FREQ * 100UL) + (tx_buffer[i] * 625UL));   // 6.25 Hz = 625 centi-Hz per tone step
    proceed = false;
    while (!proceed);
    acc += r;                                         // next symbol length (TCNT1 has just restarted, so changing OCR1A is safe)
    uint16_t n = q;
    if (acc >= 64) { acc -= 64; n++; }
    OCR1A = n - 1;
    wdt_reset();
  }

  Si5351a_Write_Reg (16, 128);
  Si5351a_Write_Reg (17, 128);

  for (uint8_t g = 0; g < gapSym; g++)                // silent gap, timed by the same timer
  {
    proceed = false;
    while (!proceed);
    wdt_reset();
  }

  cli();
  TCCR1B = 0x00;
  sei();
}

void rf_on()           // Turn on Si5351 - rf_on
 {
 PORTD |= 0b11110100;  // sets pins 2, 4, 5, 6, 7 HIGH - rf_on
 delay(10);            // SQ9GOL 1.11.2026: time for the Si5351 to start up after power-on. Without it (Mike 2.2: port + immediate I2C)
                       // the SQ9GOL board transmitted nothing, neither CW nor WSPR; the old code (digitalWrite + delay(10)) worked.
 }

void rf_off()           // Turn off Si5351 - rf_off
 {
 PORTD &= ~0b11110100;  // sets pins 2, 4, 5, 6, 7 LOW - rf_off
 }

void gps_on()
{
  DDRD &= ~(1<<PD1);
  PORTC |= 0b00001111;   // power first
  Serial.begin(9600);    // then TX idles HIGH into a powered module
  delay(1000);
  Serial.write("$PCAS04,1*18\r\n");   // SQ9GOL 1.11.2026: GPS-only again after every power-on (as in setup) - fewer GSV sentences
}

void gps_off() 
{
 Serial.end();
 DDRD  |= (1<<PD1);     // TX pin as output
 PORTD &= ~(1<<PD1);    // drive it LOW
 PORTC &= ~0b00001111;  // GPS power off
}
void software_reset() {
  wdt_enable(WDTO_15MS);
  while (1);
}
